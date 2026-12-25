#pragma once

/// @file lexer.h
/// 字句解析。1 行のソースをトークン列に変換する。

/// トークン 1 個が持てる本文の長さ（終端を含む）
#define MAX_TOKEN_LEN 128
/// 1 行に入るトークンの数。超えた分は切り捨てる
#define MAX_TOKENS_PER_LINE 128

/// トークンの種別。本文を持つのは NUMBER / IDENTIFIER / STRING / LABEL / REM だけで、
/// 残りは命令語や記号そのものを表す
enum class TokenType {
    NUMBER,
    IDENTIFIER,
    STRING,
    PRINT,
    LET,
    ASSIGN,
    PLUS,
    MINUS,
    MUL,
    DIV,
    POWER,
    LPAREN,
    RPAREN,
    GOTO,
    GOSUB,
    RETURN,
    IF,
    THEN,
    ELSE,
    ELSEIF,
    LABEL,   // *NAME 形式の行ラベル（定義・参照とも）
    REM,     // コメント（REM / ' 以降、行末まで）。本文を text に持つ
    AND, OR, NOT, XOR,  // ビット・論理演算子
    MOD_OP,  // 剰余（キーワード MOD。識別子 MOD との衝突を避けた名前）
    INTDIV,  // 整数除算 `\`
    DEF,     // DEF FN ユーザー定義関数
    OPEN, CLOSE,  // シーケンシャルファイル I/O
    RENUM, DELETE_CMD,  // 行番号振り直し・行範囲削除
    CONT, TRON, TROFF,  // 実行再開・トレース
    RANDOMIZE,          // 乱数の種の設定
    SYNC,               // 画面転送の制御（ちらつき防止）
    POWEROFF,           // 電池パスを切って電源を落とす
    WHILE, WEND,        // 前判定ループ
    USING,              // PRINT USING
    RESUME,             // ON ERROR からの復帰
    HASH,    // ファイル番号の `#`（単独の # のみ。変数末尾の # は識別子の一部）
    POKE,    // 論理メモリへの 1 バイト書き込み（PEEK は組み込み関数）
    FOR,
    TO,
    STEP,
    NEXT,
    NEW,
    LIST,
    RUN,
    READ,
    DATA,
    RESTORE,
    DIM,
    INPUT,
    END,
    STOP,
    INIT, CLEAR, NEWON, WIDTH, CONSOLE, CLS, LOCATE, REPEAT, UNTIL, AUTO,
    GET, FILES, SAVE, LOAD, KILL, NAME, AS, GPIO, ON, COLON,
    WINDOW, PSET, LINE, CIRCLE, POLY, PAINT, GET_AT, PUT_AT, COLOR,
    BRIGHTNESS,
    WAIT,
    BEEP, PLAY, MUSIC, SOUND,
    GT,
    LT,
    GTE,
    LTE,
    NEQ,
    COMMA,
    SEMICOLON,
    END_OF_FILE
};

/// トークン 1 個。text は種別によって意味が変わる（本文を持たない種別では命令語）
struct Token {
    TokenType type;            ///< 種別
    char text[MAX_TOKEN_LEN];  ///< 本文。種別によって意味が変わる（上の説明を参照）
};

/// 1 行ぶんのトークン列。固定長で、動的確保はしない
struct TokenList {
    Token tokens[MAX_TOKENS_PER_LINE]; ///< トークン列。末尾は必ず END_OF_FILE
    int size;                          ///< tokens に入っている個数

    TokenList() : size(0) {}
};

/**
 * @brief 1 行を字句解析して、呼び出し側が用意した入れ物に書く。
 *
 * TokenList は 16KB 以上あるので、値で返すと呼び出し側のスタックにその場所が
 * できる。実機のスタックは数 KB しか想定されていないため、インタプリタの
 * 実行経路ではこちらに `TokenListLease`（src/token_pool.h）の枠を渡すこと。
 *
 * @param source 終端済みの 1 行
 * @param out 書き込み先。呼び出し前の内容は捨てられる
 * @throws std::runtime_error 変数名の規則に反する語、不正な &- リテラル
 */
void lex_into(const char* source, TokenList& out);

/**
 * @brief 1 行のソースをトークン列に変換して返す。**テスト専用**。
 *
 * 戻り値の TokenList は 16KB 超あり、戻り値最適化によって
 * **呼び出し側のスタックフレームに積まれる**（実測で 16,896 バイト）。
 * 実機のスタックは 2KB しか確保していないので、src/ からこれを 1 回呼ぶだけで
 * token_pool を入れた意味が無くなり、SCRATCH_X（core 1 のスタック）まで
 * 踏み越える。インタプリタの実行経路では必ず lex_into() を使うこと。
 *
 * 定義は src/ に置いていない（tests/test_lex_support.cpp にある）ので、
 * src/ から呼ぶと実機ビルドがリンクエラーになる。tools/check.sh でも
 * src/ からの呼び出しを検出して、理由を添えて止める。
 *
 * @param source 解析する 1 行。改行は含めないこと
 *               （REM は行末までを本文に取り込むため、残っていると混ざる）
 * @return トークン列。末尾には必ず END_OF_FILE が入る。
 *         MAX_TOKENS_PER_LINE を超える分は切り捨てる
 * @throws std::runtime_error 変数名の規則に反する語、不正な &- リテラル
 */
TokenList lex(const char* source);

// ---------------------------------------------------------
// キーワード表の列挙。
//
// `token_type_to_string()` に載せ忘れた命令は LIST と SAVE で本文が空になり、
// 保存したプログラムから命令が消える（LOCATE などで実際に起きた）。
// 表を外から数えられるようにして、網羅をテストで保証する。
// ---------------------------------------------------------
/**
 * @brief 組み込み関数名か（TAB を含む）。式評価側とこの表を共有する
 * @param name 大文字化済みの語
 * @return 組み込み関数名なら true
 */
bool is_builtin_name(const char* name);

/**
 * @brief キーワード表の要素数
 * @return 登録されているキーワードの数
 */
int keyword_count();

/**
 * @brief キーワード表の名前
 * @param index 0 以上 keyword_count() 未満
 * @return キーワードの綴り。index が範囲外なら nullptr
 */
const char* keyword_name(int index);

/**
 * @brief キーワード表のトークン種別
 * @param index 0 以上 keyword_count() 未満
 * @return トークン種別。index が範囲外なら TokenType::END_OF_FILE
 */
TokenType keyword_type(int index);
