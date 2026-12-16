#include "parser.h"
#include "token_pool.h"
#include "parser_internal.h"
#include "hal_display.h"
#include "hal_battery.h"
#include "hal_sound.h"
#include <cstdio>
#include <cstdlib>

// ---------------------------------------------------------
// Interpreter State
// ---------------------------------------------------------
float last_rnd_val = 0.5f;

int current_line = -1;
bool branch_taken = false;
int branch_resume_pos = -1;
bool trace_enabled = false; // TRON/TROFF

// CONT（STOP / Ctrl-C 後の再開）の保存状態
int  cont_line  = -1;
int  cont_pos   = -1;
bool cont_valid = false;

// ON ERROR GOTO / RESUME / ERR / ERL
int  err_code = 0;
int  err_line = 0;
int  error_handler_line = 0;   // 0 = 無効
bool in_error_handler   = false;

int while_stack_line[MAX_WHILE_STACK];
int while_stack_pos[MAX_WHILE_STACK];
int while_stack_ptr = 0;

static void run_loop(int start_line, int start_pos, int max_steps);

uint16_t current_color_565 = 0xFFFF; // Default White
const uint16_t PALETTE[16] = {
    0x0000, // 0: Black
    0x001F, // 1: Blue
    0x07E0, // 2: Green
    0x07FF, // 3: Cyan
    0xF800, // 4: Red
    0xF81F, // 5: Magenta
    0xFBE0, // 6: Brown
    0xC618, // 7: Light Gray
    0x7BEF, // 8: Dark Gray
    0x55FF, // 9: Light Blue
    0x5FE0, // 10: Light Green
    0x5FFF, // 11: Light Cyan
    0xFF80, // 12: Light Red
    0xFFDF, // 13: Light Magenta
    0xFFE0, // 14: Yellow
    0xFFFF  // 15: White
};

ForLoopContext for_stack[MAX_FOR_STACK];
int for_stack_ptr = 0;

int repeat_stack_line[MAX_REPEAT_STACK];
int repeat_stack_pos[MAX_REPEAT_STACK];
int repeat_stack_ptr = 0;

int call_stack[MAX_CALL_STACK];
int call_stack_pos[MAX_CALL_STACK];
int call_stack_ptr = 0;

Value data_buffer[MAX_DATA_BUFFER];
int data_buffer_size = 0;
int data_ptr = 0;

LabelEntry label_table[MAX_LABELS];
int label_table_size = 0;

// AUTO 行番号生成モードの保留状態。parse_and_execute が立て、repl が消費する。
static bool g_auto_pending = false;
static int  g_auto_start = 10;
static int  g_auto_step  = 10;

bool auto_mode_requested(int* start, int* step) {
    if (!g_auto_pending) return false;
    g_auto_pending = false;
    if (start) *start = g_auto_start;
    if (step)  *step  = g_auto_step;
    return true;
}

int resolve_label(const char* name) {
    for (int i = 0; i < label_table_size; i++) {
        if (strcmp(label_table[i].name, name) == 0) return label_table[i].line;
    }
    return -1;
}

// ---------------------------------------------------------
// Error reporting
// ---------------------------------------------------------
// エラーメッセージから Hu-BASIC のエラーコード（MANUAL の一覧）を推定する。
// 0 を返したら該当コードなし（メッセージ本文だけを表示する）。
// メッセージの分類ではなくキーワード照合なので、順序に依存する点に注意。
static int basic_error_code(const char* msg) {
    if (strstr(msg, "Out of Memory") || strstr(msg, "Heap Overflow") ||
        strstr(msg, "Stack Overflow") || strstr(msg, "Program too large")) return 7;   // Out of memory
    if (strstr(msg, "Syntax Error") || strstr(msg, "Syntax error") ||
        strstr(msg, "parenthesis") || strstr(msg, "Expected") ||
        strstr(msg, "Unrecognized")) return 2;                                           // Syntax error
    if (strstr(msg, "Type Mismatch") || strstr(msg, "Type mismatch")) return 13;        // Type mismatch
    if (strstr(msg, "Division by zero")) return 11;                                      // Division by zero
    if (strstr(msg, "Duplicate definition")) return 10;                                 // Duplicate definition
    if (strstr(msg, "target line not found") || strstr(msg, "No line after") ||
        strstr(msg, "Undefined line")) return 8;                                        // Undefined line number
    if (strstr(msg, "out of bounds") || strstr(msg, "Subscript") ||
        strstr(msg, "Array index")) return 9;                                           // Subscript out of range
    if (strstr(msg, "File Error") || strstr(msg, "File not found")) return 26;          // File not found
    if (strstr(msg, "not yet implemented") || strstr(msg, "Reserved")) return 34;       // Reserved feature
    if (strstr(msg, "Illegal function call") || strstr(msg, "Invalid color") ||
        strstr(msg, "TOUCH argument") || strstr(msg, "supports")) return 5;             // Illegal function call
    return 0;
}

// 実行時エラーを表示する。line < 0 はダイレクトモード（行番号なし）。
static void report_error(const char* what, int line) {
    int code = basic_error_code(what);
    char buf[192];
    if (line >= 0) {
        if (code > 0) snprintf(buf, sizeof(buf), "Error %d in line %d: %s\n", code, line, what);
        else          snprintf(buf, sizeof(buf), "Error in line %d: %s\n", line, what);
    } else {
        if (code > 0) snprintf(buf, sizeof(buf), "Error %d: %s\n", code, what);
        else          snprintf(buf, sizeof(buf), "%s\n", what);
    }
    basic_print(buf);
}

// ---------------------------------------------------------
// Public API
// ---------------------------------------------------------
// 行番号つきの行を格納する（実行はしない）
static void store_numbered_line(const TokenList& tokens) {
    int line_num = atoi(tokens.tokens[0].text);
    TokenListLease lease;            // 16KB 超なのでスタックに積まない
    TokenList& remainder = lease.get();
    int j = 0;
    for (int i = 1; i < tokens.size; i++) remainder.tokens[j++] = tokens.tokens[i];
    remainder.size = j;
    store_line(line_num, remainder);
}

// LIST / LIST 100 / LIST 100-200 / LIST 100- / LIST -200
static void command_list(const TokenList& tokens) {
    int from = 0, to = 65535, p = 1;
    bool single = false;

    if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
        from = atoi(tokens.tokens[p].text); p++;
        single = true; // ここで終われば 1 行だけ
    }
    if (p < tokens.size && tokens.tokens[p].type == TokenType::MINUS) {
        p++;
        single = false;
        if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
            to = atoi(tokens.tokens[p].text); p++;
        }
    }
    if (single) to = from;

    list_program(from, to);
}

static void command_new() {
    hal_sound_stop(); // 再生中の演奏も止める
    basic_files_close_all();
    clear_program();
}

static void command_cont() {
    if (!cont_valid) {
        basic_print("Can't continue\n");
        return;
    }
    cont_valid = false; // 再開は 1 回きり（次の STOP/Break で再び有効になる）
    run_loop(cont_line, cont_pos, -1);
}

// RENUM [新開始 [, 刻み]] — 既定 10, 10
static void command_renum(const TokenList& tokens) {
    int start = 10, step = 10, p = 1;
    if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
        start = atoi(tokens.tokens[p].text); p++;
        if (p < tokens.size && tokens.tokens[p].type == TokenType::COMMA) {
            p++;
            if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
                step = atoi(tokens.tokens[p].text); p++;
            }
        }
    }
    if (start < 1) start = 10;
    if (step < 1) step = 10;
    renum_program(start, step);
}

// AUTO [開始番号 [, 刻み]] — 行番号自動生成モードを要求する。
// 実際に行番号を出すのは対話入力を持つ repl 側（auto_mode_requested）
static void command_auto(const TokenList& tokens) {
    int start = 10, step = 10, p = 1;
    if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
        start = atoi(tokens.tokens[p].text); p++;
    }
    if (p < tokens.size && tokens.tokens[p].type == TokenType::COMMA) {
        p++;
        if (p < tokens.size && tokens.tokens[p].type == TokenType::NUMBER) {
            step = atoi(tokens.tokens[p].text); p++;
        }
    }
    if (start < 0) start = 0;
    if (step <= 0) step = 10; // 刻み 0 や負値は既定に戻す（無限ループ回避）

    g_auto_pending = true;
    g_auto_start = start;
    g_auto_step = step;
}

// ダイレクトモードでしか意味を持たない命令の結果
enum class DirectResult {
    NotDirect,  // ここの担当ではない。通常の文として実行する
    Handled,    // 実行した
    LineStored, // 行番号つきだったので格納した（実行はしていない）
};

// プログラムの編集や実行を指示する命令。行の途中には書けないので、
// 通常の文の実行ループとは別にここで捌く
static DirectResult execute_direct_command(const TokenList& tokens) {
    switch (tokens.tokens[0].type) {
        case TokenType::NUMBER: store_numbered_line(tokens); return DirectResult::LineStored;
        case TokenType::NEW:    command_new();               break;
        case TokenType::LIST:   command_list(tokens);        break;
        case TokenType::RUN:    run_program();               break;
        case TokenType::CONT:   command_cont();              break;
        case TokenType::RENUM:  command_renum(tokens);       break;
        case TokenType::AUTO:   command_auto(tokens);        break;
        case TokenType::SAVE:  { int p = 0; execute_save(tokens, p);  break; }
        case TokenType::LOAD:  { int p = 0; execute_load(tokens, p);  break; }
        case TokenType::FILES: { int p = 0; execute_files(tokens, p); break; }
        default: return DirectResult::NotDirect;
    }
    return DirectResult::Handled;
}

// `:` で区切られた文を順に実行する。分岐したらそこで抜ける
static void execute_statement_sequence(const TokenList& tokens) {
    int pos = 0;
    branch_taken = false;
    while (pos < tokens.size && tokens.tokens[pos].type != TokenType::END_OF_FILE) {
        execute_statement(tokens, pos);
        if (branch_taken) break;
        if (pos < tokens.size && tokens.tokens[pos].type == TokenType::COLON) pos++;
        else break;
    }
}

bool parse_and_execute(const TokenList& tokens) {
    if (tokens.size == 0 || tokens.tokens[0].type == TokenType::END_OF_FILE) return false;

    try {
        DirectResult result = execute_direct_command(tokens);
        if (result == DirectResult::LineStored) return true;
        if (result == DirectResult::NotDirect) execute_statement_sequence(tokens);
    } catch (const std::exception& e) {
        report_error(e.what(), -1); // ダイレクトモード（行番号なし）
    }
    return false;
}

// RUN の前に、行ラベルと DATA を先に集めておく。
//
// GOTO / READ はプログラムのどこからでも前方のラベルや DATA を参照できるので、
// 実行に入る前に 1 度だけ全行を走査して表を作る。
static void prescan_labels_and_data() {
    TokenListLease prescan; // 実行に入る前に返すので、run_loop の枠とは別で足りる
    uint16_t ptr = MEMORY_TEXT_BASE;
    while (true) {
        if (logical_memory[ptr+2] == 0 && logical_memory[ptr+3] == 0 && ptr != MEMORY_TEXT_BASE) break;
        int line_no = prog_line_no(ptr);
        get_detokenized_line(ptr, prescan.get());
        const TokenList& tokens = prescan.get();

        // 行頭のラベル定義（`100 *LOOP ...`）を表に登録する
        if (tokens.size > 0 && tokens.tokens[0].type == TokenType::LABEL &&
            label_table_size < MAX_LABELS) {
            // 同名ラベルは最初の定義を優先（重複は無視）
            if (resolve_label(tokens.tokens[0].text) < 0) {
                copy_string(label_table[label_table_size].name, MAX_TOKEN_LEN,
                            tokens.tokens[0].text);
                label_table[label_table_size].line = line_no;
                label_table_size++;
            }
        }

        if (tokens.size > 0 && tokens.tokens[0].type == TokenType::DATA) {
            int pos = 1;
            while (pos < tokens.size && tokens.tokens[pos].type != TokenType::END_OF_FILE) {
                if (data_buffer_size < MAX_DATA_BUFFER) {
                    data_buffer[data_buffer_size++] = parse_relation(tokens, pos);
                }
                if (pos < tokens.size && tokens.tokens[pos].type == TokenType::COMMA) pos++;
                else if (pos < tokens.size && tokens.tokens[pos].type != TokenType::END_OF_FILE) break;
            }
        }
        uint16_t next_ptr = prog_next_ptr(ptr);
        if (next_ptr == 0) break;
        ptr = next_ptr;
    }
}

void run_program(int max_steps) {
    // RUN のたびに変数と配列を初期化する。
    // これをしないと DIM が実行のたびに配列ヒープを食い潰し、
    // 2 回目の RUN が Out of Memory になる
    execute_clear();

    // RUN のたびに乱数の種を撒き直す。これが無いと電源投入後は毎回同じ
    // 乱数列になり、ゲームの展開が固定される。再現したいプログラムは
    // 先頭で RANDOMIZE n（または RND(-n)）を書けば上書きできる
    srand(basic_random_seed_source());
    last_rnd_val = 0.5f;

    for_stack_ptr = 0;
    repeat_stack_ptr = 0;
    call_stack_ptr = 0;
    while_stack_ptr = 0;
    cont_valid = false;
    error_handler_line = 0;
    in_error_handler = false;
    err_code = 0;
    err_line = 0;

    // Pre-scan DATA statements and line labels
    data_buffer_size = 0;
    data_ptr = 0;
    label_table_size = 0;

    prescan_labels_and_data();

    // Interpreter loop
    uint16_t ptr = MEMORY_TEXT_BASE;
    if (logical_memory[ptr+2] == 0 && logical_memory[ptr+3] == 0 && ptr != MEMORY_TEXT_BASE) return;
    run_loop(prog_line_no(ptr), -1, max_steps);
}

// Ctrl-C による中断。
//
// 実行ループの定期チェックからも、入力待ちで塞がっている最中（INPUT）からも
// 呼ぶ。塞がっている間は実行ループが回らないので、そこで押された Ctrl-C は
// 読み取った側が自分で中断させる必要がある。
void basic_break_program() {
    hal_sound_stop(); // 非同期で鳴っている演奏も止める

    if (current_line < 0) { // ダイレクトモード。止めるプログラムが無い
        basic_print("Break\n");
        branch_taken = true;
        return;
    }

    // CONT でこの行の頭から再開できるようにする
    cont_line  = current_line;
    cont_pos   = -1;
    cont_valid = true;

    char buf[64];
    snprintf(buf, sizeof(buf), "Break in %d\n", current_line);
    basic_print(buf);

    current_line = -1;
    branch_taken = true;
}

// 実行を止める要求が来ていないか見る。止めるべきなら true。
//
// 電源ボタンと Ctrl-C は、どちらも実行中の行の切れ目でしか見られない。
// 反応が鈍らないよう十分短い間隔で確認する
static bool run_loop_interrupted(int steps) {
    if ((steps & 0x0F) != 0) return false;

    // 電源ボタンの長押しは実行中でも効かせる（物理的な電源スイッチなので）。
    // 戻ってきた＝電源が切れなかった。ファイルは閉じてあるので実行は続けない
    if (hal_battery_power_key_held()) {
        basic_power_off();
        return true;
    }
    // Ctrl-C による中断。無限ループから抜ける唯一の手段
    if (hal_system_break_requested()) {
        basic_break_program();
        return true;
    }
    return false;
}

// 行の実行で投げられた例外を捌く。ON ERROR GOTO があればそこへ飛ばす。
// @return まだ実行を続けるなら true、抜けるなら false
static bool handle_runtime_error(const std::exception& e, int& steps) {
    // ハンドラ内で起きたエラーは通常どおり表示して止める（無限に飛ばさない）
    if (error_handler_line <= 0 || in_error_handler) {
        report_error(e.what(), current_line);
        return false;
    }
    int code = basic_error_code(e.what());
    err_code = (code > 0) ? code : 99; // 表に無いエラーは 99
    err_line = current_line;
    in_error_handler = true;
    current_line = error_handler_line;
    steps++;
    return true;
}

// 次に実行する行へ進む。最後の行なら current_line を -1 にして終わらせる
static void advance_to_next_line(uint16_t line_ptr) {
    uint16_t next_ptr = prog_next_ptr(line_ptr);
    bool at_end = (next_ptr == 0) ||
                  (logical_memory[next_ptr+2] == 0 && logical_memory[next_ptr+3] == 0);
    current_line = at_end ? -1 : prog_line_no(next_ptr);
}

// 実行ループ本体。RUN は先頭行から、CONT は中断位置から入る。
// start_pos が 0 以上なら、その行をその位置（文の区切り）から再開する。
static void run_loop(int start_line, int start_pos, int max_steps) {
    current_line = start_line;
    TokenListLease lease; // 実行中の行の入れ物。ループを抜けるまで借りたまま
    int steps = 0;
    int resume_pos = start_pos; // 行頭ではなく途中から始める場合の位置（-1 は行頭）

    while (current_line != -1 && (max_steps == -1 || steps < max_steps)) {
        if (run_loop_interrupted(steps)) break;

        uint16_t line_ptr = find_program_line(current_line);
        if (line_ptr == 0xFFFF) break;

        if (trace_enabled) { // TRON: 実行する行番号を [N] 形式で流す
            char tb[16];
            snprintf(tb, sizeof(tb), "[%d]", current_line);
            basic_print(tb);
        }

        get_detokenized_line(line_ptr, lease.get());
        const TokenList& tokens = lease.get();
        int pos = 0;
        // 直前の分岐が「行の途中」への復帰（RETURN / NEXT / UNTIL）を要求していたら
        // その位置から再開する。復帰位置は文の区切り（`:`）を指すので 1 つ読み飛ばす
        if (resume_pos >= 0) {
            pos = resume_pos;
            if (pos < tokens.size && tokens.tokens[pos].type == TokenType::COLON) pos++;
        }
        resume_pos = -1;
        branch_taken = false;
        branch_resume_pos = -1;

        try {
            while (pos < tokens.size && tokens.tokens[pos].type != TokenType::END_OF_FILE) {
                execute_statement(tokens, pos);
                if (branch_taken) break;
                if (pos < tokens.size && tokens.tokens[pos].type == TokenType::COLON) pos++;
                else break;
            }
        } catch (const std::exception& e) {
            if (handle_runtime_error(e, steps)) continue;
            break;
        }

        // 制御構文が行内復帰位置を指定していれば次の行でそこから再開する
        if (branch_taken) resume_pos = branch_resume_pos;
        else advance_to_next_line(line_ptr);
        steps++;
    }

    // プログラムが SYNC OFF のまま終わると、以降 LCD に何も出なくなって
    // 固まったように見える。中断・エラーで抜けた場合も必ずここを通る
    hal_display_set_deferred(false);
}
