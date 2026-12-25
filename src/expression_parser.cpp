#include "parser_internal.h"
#include "hal_touch.h"
#include "hal_display.h"
#include "hal_battery.h"
#include "hal_adc.h"
#include "hal_imu.h"
#include "hal_rtc.h"
#include "hal_gpio.h"
#include <stdexcept>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cerrno>
#include <climits>

static int to_int_operand(const Value& v, const char* op);

void require_token(const TokenList& tokens, int& pos, TokenType expected, const char* err_msg) {
    if (pos >= tokens.size || tokens.tokens[pos].type != expected) {
        throw std::runtime_error(err_msg);
    }
}

// 組み込み関数名かどうか。表は字句解析側（lexer.cpp）に 1 つだけ置いてある。
// ここに写しを持つと、関数を足したときに片方だけ直して食い違う。
//
// TAB だけは別扱い。字句解析では変数名の検査を飛ばすために表へ入れてあるが、
// 式の中の関数ではなく PRINT の書式指定なので、式評価は担当しない。
static bool is_builtin_function(const char* name) {
    if (strcmp(name, "TAB") == 0) return false;
    return is_builtin_name(name);
}

// 引数の数・型が合わないときの共通エラー（メッセージは従来と同一）
static void need_args(bool ok, const char* fn_name) {
    if (!ok) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Type Mismatch/Arg Count in %s", fn_name);
        throw std::runtime_error(buf);
    }
}

// 組み込み関数の評価。名前で 4 群に分けてある。どれも「担当なら handled を
// true にして値を返し、当たらなければ handled を false にして抜ける」。
// 群の中身は if/else if の連鎖なので、最後まで落ちたら自分の担当ではない。

// 数値計算（引数も戻り値も数値）
static Value eval_math_function(const char* var_name, Value* args, int arg_count, bool& handled) {
    handled = true;
    if (strcmp(var_name, "ABS") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "ABS");
        return Value(std::abs(args[0].num_val));
    } else if (strcmp(var_name, "INT") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "INT");
        return Value(std::floor(args[0].num_val));
    } else if (strcmp(var_name, "SGN") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "SGN");
        return Value((args[0].num_val > 0) ? 1.0f : (args[0].num_val < 0) ? -1.0f : 0.0f);
    } else if (strcmp(var_name, "SQR") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "SQR");
        if (args[0].num_val < 0) throw std::runtime_error("Math Error: SQR of negative number");
        return Value(std::sqrt(args[0].num_val));
    } else if (strcmp(var_name, "SIN") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "SIN");
        return Value(std::sin(args[0].num_val));
    } else if (strcmp(var_name, "COS") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "COS");
        return Value(std::cos(args[0].num_val));
    } else if (strcmp(var_name, "TAN") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "TAN");
        return Value(std::tan(args[0].num_val));
    } else if (strcmp(var_name, "LOG") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "LOG");
        if (args[0].num_val <= 0) throw std::runtime_error("Math Error: LOG of non-positive number");
        return Value(std::log(args[0].num_val));
    } else if (strcmp(var_name, "EXP") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "EXP");
        return Value(std::exp(args[0].num_val));
    } else if (strcmp(var_name, "PEEK") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "PEEK");
        int addr = static_cast<int>(args[0].num_val);
        if (addr < 0 || addr > 65535) throw std::runtime_error("Illegal function call: PEEK address out of range");
        return Value((int)logical_memory[addr]); // 論理メモリの 1 バイト（0-255）
    } else if (strcmp(var_name, "RND") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "RND");
        float n = args[0].num_val;
        if (n < 0) {
            srand(static_cast<unsigned int>(std::abs(n)));
            last_rnd_val = static_cast<float>(rand()) / static_cast<float>(RAND_MAX);
            return Value(last_rnd_val);
        } else if (n == 0) {
            return Value(last_rnd_val);
        } else {
            last_rnd_val = static_cast<float>(rand()) / static_cast<float>(RAND_MAX);
            return Value(last_rnd_val * n);
        }
    }

    handled = false; // どれにも当たらなかった
    return Value();
}

// 文字列から取り出す・探す
static Value eval_string_slice_function(const char* var_name, Value* args, int arg_count, bool& handled) {
    handled = true;
    if (strcmp(var_name, "LEN") == 0) {
        need_args(arg_count == 1 && args[0].type == Value::Type::STR, "LEN");
        return Value((float)strlen(args[0].str_val));
    } else if (strcmp(var_name, "MID$") == 0) {
        need_args(arg_count == 3 && args[0].type == Value::Type::STR && args[1].is_numeric() && args[2].is_numeric(), "MID$");
        int start = static_cast<int>(args[1].num_val) - 1; 
        int len = static_cast<int>(args[2].num_val);
        char* s = args[0].str_val;
        if (start < 0) start = 0;
        if (len < 0) len = 0;
        if (start >= (int)strlen(s)) return Value("");
        char buf[128];
        snprintf(buf, sizeof(buf), "%.*s", len, s + start);
        return Value(buf);
    } else if (strcmp(var_name, "LEFT$") == 0) {
        need_args(arg_count == 2 && args[0].type == Value::Type::STR && args[1].is_numeric(), "LEFT$");
        int len = static_cast<int>(args[1].num_val);
        char* s = args[0].str_val;
        if (len < 0) len = 0;
        if (len >= (int)strlen(s)) return Value(s);
        char buf[128];
        snprintf(buf, sizeof(buf), "%.*s", len, s);
        return Value(buf);
    } else if (strcmp(var_name, "RIGHT$") == 0) {
        need_args(arg_count == 2 && args[0].type == Value::Type::STR && args[1].is_numeric(), "RIGHT$");
        int len = static_cast<int>(args[1].num_val);
        char* s = args[0].str_val;
        int s_len = strlen(s);
        if (len < 0) len = 0;
        if (len >= s_len) return Value(s);
        return Value(s + s_len - len);
    } else if (strcmp(var_name, "INSTR") == 0) {
        // INSTR(文字列, 検索語) または INSTR(開始位置, 文字列, 検索語)。1 始まり、無ければ 0
        int start = 1;
        const Value* hay;
        const Value* nee;
        if (arg_count == 2) {
            hay = &args[0]; nee = &args[1];
        } else {
            need_args(arg_count == 3 && args[0].is_numeric(), "INSTR");
            start = (int)args[0].num_val;
            hay = &args[1]; nee = &args[2];
        }
        need_args(hay->type == Value::Type::STR && nee->type == Value::Type::STR, "INSTR");
        int hlen = (int)strlen(hay->str_val);
        if (start < 1) start = 1;
        if (start > hlen) return Value(0);
        if (nee->str_val[0] == '\0') return Value(start); // 空文字列は開始位置に一致
        const char* found = strstr(hay->str_val + (start - 1), nee->str_val);
        return Value(found ? (int)(found - hay->str_val) + 1 : 0);
    }

    handled = false; // どれにも当たらなかった
    return Value();
}

// 文字列を作る・型を変換する
static Value eval_string_build_function(const char* var_name, Value* args, int arg_count, bool& handled) {
    handled = true;
    if (strcmp(var_name, "CHR$") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "CHR$");
        char buf[2] = {(char)args[0].num_val, '\0'};
        return Value(buf);
    } else if (strcmp(var_name, "ASC") == 0) {
        need_args(arg_count == 1 && args[0].type == Value::Type::STR, "ASC");
        if (args[0].str_val[0] == '\0') return Value(0.0f);
        return Value((float)static_cast<unsigned char>(args[0].str_val[0]));
    } else if (strcmp(var_name, "VAL") == 0) {
        need_args(arg_count == 1 && args[0].type == Value::Type::STR, "VAL");
        return Value((float)atof(args[0].str_val));
    } else if (strcmp(var_name, "STR$") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "STR$");
        char buf[32];
        snprintf(buf, sizeof(buf), "%g", args[0].num_val);
        return Value(buf);
    } else if (strcmp(var_name, "STRING$") == 0) {
        // STRING$(個数, 文字列) / STRING$(個数, 文字コード) — 先頭 1 文字を繰り返す
        need_args(arg_count == 2 && args[0].is_numeric(), "STRING$");
        char ch;
        if (args[1].type == Value::Type::STR) {
            need_args(args[1].str_val[0] != '\0', "STRING$");
            ch = args[1].str_val[0];
        } else {
            ch = (char)(int)args[1].num_val;
        }
        int n = (int)args[0].num_val;
        if (n < 0) n = 0;
        if (n > 127) n = 127; // str_val の上限
        char buf[128];
        memset(buf, ch, n);
        buf[n] = '\0';
        return Value(buf);
    } else if (strcmp(var_name, "SPACE$") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "SPACE$");
        int n = (int)args[0].num_val;
        if (n < 0) n = 0;
        if (n > 127) n = 127;
        char buf[128];
        memset(buf, ' ', n);
        buf[n] = '\0';
        return Value(buf);
    } else if (strcmp(var_name, "HEX$") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "HEX$");
        char buf[16];
        snprintf(buf, sizeof(buf), "%X", (unsigned)(int)args[0].num_val);
        return Value(buf);
    }

    handled = false; // どれにも当たらなかった
    return Value();
}

// 画面・センサー・GPIO
static Value eval_device_function(const char* var_name, Value* args, int arg_count, bool& handled) {
    handled = true;
    if (strcmp(var_name, "POINT") == 0) {
        // POINT(x, y): 画面の色番号（0-15）を返す。画面外は -1。
        // 座標は WINDOW のユーザー座標系に従う（描画コマンドと同じ）
        need_args(arg_count == 2 && args[0].is_numeric() && args[1].is_numeric(), "POINT");
        int sx, sy;
        user_to_screen(args[0].num_val, args[1].num_val, sx, sy);
        int scr_w, scr_h;
        hal_display_get_info(scr_w, scr_h); // 画面サイズは HAL に問い合わせる
        if (sx < 0 || sx >= scr_w || sy < 0 || sy >= scr_h) return Value(-1);
        uint16_t c565 = hal_graphics_get_pixel(sx, sy);
        for (int i = 0; i < 16; i++) {
            if (PALETTE[i] == c565) return Value(i);
        }
        return Value(-1); // パレット外の色（通常は起こらない）
    } else if (strcmp(var_name, "BATTERY") == 0) {
        // BATTERY(0)=電圧 mV / (1)=残量の目安 % / (2)=電池の接続推定 / (3)=USB 給電中か
        need_args(arg_count == 1 && args[0].is_numeric(), "BATTERY");
        int mv = hal_battery_millivolts();
        switch ((int)args[0].num_val) {
            case 0: return Value(mv);
            case 1: return Value(battery_percent_from_mv(mv));
            // BATTERY(2) は 1=有り / 2=判別不能。数は BatteryPresence の値と対
            case 2: return Value(static_cast<int>(
                        battery_presence(mv, hal_battery_usb_connected())));
            case 3:
                // USB から給電されているか。VBUS を読む線が無いので
                // USB シリアルの接続で代用している（充電器だけの接続は 0）
                return Value(hal_battery_usb_connected());
            default:
                throw std::runtime_error("BATTERY argument must be 0 to 3");
        }
    } else if (strcmp(var_name, "PIN") == 0) {
        // PIN(n): GPIO n の入力レベルを 0/1 で返す。
        // 事前に GPIO n, 0 [, , プル] で入力に設定しておくこと。
        need_args(arg_count == 1 && args[0].is_numeric(), "PIN");
        int pin = (int)args[0].num_val;
        if (pin < 0 || pin > 29) throw std::runtime_error("PIN argument must be 0 to 29");
        return Value(hal_gpio_read(pin) ? 1.0f : 0.0f);
    } else if (strcmp(var_name, "ADIN") == 0) {
        // ADIN(n): GPIO n のアナログ入力 0-4095。ミリボルトは ADIN(n)*3300/4095。
        need_args(arg_count == 1 && args[0].is_numeric(), "ADIN");
        int pin = (int)args[0].num_val;
        if (pin == 26) {
            // BAT_EN。アナログ入力にすると電源ラッチが外れる恐れがあるので触らせない
            throw std::runtime_error("GPIO26 is BAT_EN and cannot be used for ADIN");
        }
        int raw = hal_adc_read_raw(pin);
        if (raw < 0) throw std::runtime_error("ADIN argument must be 27, 28, or 29");
        return Value((float)raw);
    } else if (strcmp(var_name, "ACCEL") == 0) {
        // ACCEL(n): 加速度をミリ G で返す（0=X / 1=Y / 2=Z、1G = 1000）
        need_args(arg_count == 1 && args[0].is_numeric(), "ACCEL");
        int axis = (int)args[0].num_val;
        if (axis < 0 || axis > 2) throw std::runtime_error("ACCEL argument must be 0, 1, or 2");
        return Value((float)hal_imu_accel_mg(axis));
    } else if (strcmp(var_name, "GYRO") == 0) {
        // GYRO(n): 角速度を度/秒で返す（0=X / 1=Y / 2=Z）
        need_args(arg_count == 1 && args[0].is_numeric(), "GYRO");
        int axis = (int)args[0].num_val;
        if (axis < 0 || axis > 2) throw std::runtime_error("GYRO argument must be 0, 1, or 2");
        return Value((float)hal_imu_gyro_dps(axis));
    }

    handled = false; // どれにも当たらなかった
    return Value();
}

// ファイルとタッチ
static Value eval_file_function(const char* var_name, Value* args, int arg_count, bool& handled) {
    handled = true;
    if (strcmp(var_name, "EOF") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "EOF");
        return Value(basic_file_eof((int)args[0].num_val));
    } else if (strcmp(var_name, "TOUCH") == 0) {
        need_args(arg_count == 1 && args[0].is_numeric(), "TOUCH");
        int n = static_cast<int>(args[0].num_val);
        switch (n) {
            case 0: return Value((float)hal_touch_get_x());
            case 1: return Value((float)hal_touch_get_y());
            case 2: return Value((float)hal_touch_is_touched());
            default: throw std::runtime_error("TOUCH argument must be 0, 1, or 2");
        }
    }

    handled = false; // どれにも当たらなかった
    return Value();
}

static Value evaluate_builtin_function(const char* var_name, Value* args, int arg_count) {
    using Group = Value (*)(const char*, Value*, int, bool&);
    static const Group GROUPS[] = {
        eval_math_function, eval_string_slice_function, eval_string_build_function,
        eval_device_function, eval_file_function,
    };
    for (Group group : GROUPS) {
        bool handled = false;
        Value v = group(var_name, args, arg_count, handled);
        if (handled) return v;
    }
    throw std::runtime_error("Unknown Function");
}

static Value parse_power_expr(const TokenList& tokens, int& pos);

// `NAME(...)` の中身。ユーザー定義関数・組み込み関数・配列参照のいずれか。
// 引数はここで先に評価しておく（get_array() が返す静的な ArrayRef を
// 受け取ったあとで式を評価すると、その式の中の配列参照に上書きされる）
static Value parse_call_or_subscript(const char* var_name, const TokenList& tokens, int& pos) {
    pos++; // '('
    Value args[16];
    int arg_count = 0;
    args[arg_count++] = parse_relation(tokens, pos);
    while (pos < tokens.size && tokens.tokens[pos].type == TokenType::COMMA) {
        pos++;
        if (arg_count < 16) args[arg_count++] = parse_relation(tokens, pos);
        else { parse_relation(tokens, pos); arg_count++; } 
    }
    require_token(tokens, pos, TokenType::RPAREN, "Syntax Error: Expected ')' for function or array");
    pos++; 
    
    // DEF FN で定義したユーザー関数を優先して判定する。
    // `FN` で始まる名前は関数用に予約されており、未定義ならその旨を返す。
    if (var_name[0] == 'F' && var_name[1] == 'N' && var_name[2] != '\0') {
        if (!is_user_func(var_name)) throw std::runtime_error("Undefined function");
        if (arg_count != 1) throw std::runtime_error("FN takes exactly one argument");
        return call_user_func(var_name, args[0]);
    }

    if (is_builtin_function(var_name)) {
        return evaluate_builtin_function(var_name, args, arg_count);
    }

    ArrayRef* arr = get_array(var_name);
    if (!arr) throw std::runtime_error("Array not dimensioned");
    int flat_idx;
    if (arg_count == 1) {
        if (!args[0].is_numeric())
            throw std::runtime_error("Type Mismatch: Array index must be numeric");
        flat_idx = flatten_array_index(arr, static_cast<int>(args[0].num_val));
    } else if (arg_count == 2) {
        if (!args[0].is_numeric() || !args[1].is_numeric())
            throw std::runtime_error("Type Mismatch: Array index must be numeric");
        flat_idx = flatten_array_index(arr,
            static_cast<int>(args[0].num_val),
            static_cast<int>(args[1].num_val));
    } else {
        throw std::runtime_error("Syntax Error: Arrays support 1 or 2 dimensions");
    }
    return read_heap_value(arr->start_addr + (flat_idx * 8));
}

// TIMER / CPUTEMP / TIME$ / DATE$ / ERR / ERL は括弧なしで書く組み込み値。
// 担当なら out に入れて true。変数名かもしれないので、当たらなければ false
static bool read_nullary_builtin(const char* var_name, Value& out) {
    // TIMER / CPUTEMP / ERR / ERL は括弧なしの組み込み値
    if (strcmp(var_name, "TIMER") == 0) { out = Value((float)hal_system_millis()); return true; }
    // TEMP という名前は変数として使われがちなので CPUTEMP にしてある
    if (strcmp(var_name, "CPUTEMP") == 0) { out = Value(hal_adc_read_temp_c()); return true; }
    if (strcmp(var_name, "TIME$") == 0 || strcmp(var_name, "DATE$") == 0) {
        RtcTime t;
        if (!hal_rtc_get(&t)) throw std::runtime_error("RTC not found");
        char buf[16];
        if (var_name[0] == 'T')
            snprintf(buf, sizeof(buf), "%02d:%02d:%02d", t.hour, t.minute, t.second);
        else
            snprintf(buf, sizeof(buf), "%04d-%02d-%02d", t.year, t.month, t.day);
        out = Value(buf);
        return true;
    }
    if (strcmp(var_name, "ERR") == 0) { out = Value(err_code); return true; }
    if (strcmp(var_name, "ERL") == 0) { out = Value(err_line); return true; }
    return false;
}

static Value parse_factor(const TokenList& tokens, int& pos) {
    if (pos >= tokens.size) return Value(0.0f);
    const Token& t = tokens.tokens[pos]; // 132 バイトの Token を毎回コピーしない

    if (t.type == TokenType::PLUS) {
        pos++; 
        Value v = parse_factor(tokens, pos);
        if (!v.is_numeric()) throw std::runtime_error("Type Mismatch: Unary + on string");
        return v;
    }
    if (t.type == TokenType::MINUS) {
        pos++; 
        Value v = parse_factor(tokens, pos);
        if (v.type == Value::Type::STR) throw std::runtime_error("Type Mismatch: Unary - on string");
        if (v.type == Value::Type::INT) return Value(-v.int_val);
        return Value(-v.num_val);
    }
    if (t.type == TokenType::NUMBER) {
        pos++;
        // &H..（16進）/ &B..（2進）リテラル。字句解析が原文のまま渡してくる
        if (t.text[0] == '&') {
            long v = strtol(t.text + 2, nullptr, (t.text[1] == 'H') ? 16 : 2);
            return Value((int)v);
        }
        // 小数点か指数部があれば実数。指数部を見落とすと strtol が 'E' で
        // 止まり、`1E30` が 1 になってしまう
        bool is_real = false;
        for (int i = 0; t.text[i]; i++) {
            char c = t.text[i];
            if (c == '.' || c == 'E' || c == 'e') { is_real = true; break; }
        }

        // 小数点も指数部も無ければ整数として読む。
        //
        // float を経由して int に落とす書き方だと、2^24 を超えた時点で値が
        // 丸まる（2147483647 は float では 2^31 になる）。範囲の判定も丸めた値で
        // 行うことになり、int に収まらない値を int へ変換してしまう。
        // strtol で直接読み、収まらないものだけ float に落とす
        if (!is_real) {
            errno = 0;
            char* end = nullptr;
            long v = strtol(t.text, &end, 10);
            if (errno != ERANGE && v >= INT_MIN && v <= INT_MAX)
                return Value((int)v);
        }
        return Value((float)atof(t.text));
    }
    if (t.type == TokenType::STRING) {
        pos++; return Value((const char*)t.text);
    }
    if (t.type == TokenType::IDENTIFIER) {
        const char* var_name = t.text; // トークンのテキストは null 終端済み。コピー不要
        pos++;

        if (pos < tokens.size && tokens.tokens[pos].type == TokenType::LPAREN) {
            return parse_call_or_subscript(var_name, tokens, pos);
        }
        
        Value nullary;
        if (read_nullary_builtin(var_name, nullary)) return nullary;

        Value v_val;
        if (!get_variable(var_name, v_val)) {
            int len = strlen(var_name);
            if (len > 0 && var_name[len - 1] == '$') return Value("");
            return Value(0.0f);
        }
        return v_val;
    }
    if (t.type == TokenType::LPAREN) {
        pos++; 
        Value val = parse_relation(tokens, pos);
        require_token(tokens, pos, TokenType::RPAREN, "Missing closing parenthesis");
        pos++;
        return val;
    }
    throw std::runtime_error("Syntax Error in expression");
}

static Value parse_power_expr(const TokenList& tokens, int& pos) {
    Value val = parse_factor(tokens, pos);
    while (pos < tokens.size) {
        if (tokens.tokens[pos].type != TokenType::POWER) break;
        pos++;
        Value next_val = parse_factor(tokens, pos);
        if (val.type == Value::Type::STR || next_val.type == Value::Type::STR) throw std::runtime_error("Type Mismatch: Power on string");
        val.num_val = std::pow(val.num_val, next_val.num_val);
        val.type = Value::Type::NUM;
    }
    return val;
}

// 数値を int に直す。範囲外は弾く（宣言のコメントに理由）
int value_to_int(const Value& v, const char* what) {
    if (v.type == Value::Type::INT) return v.int_val;
    if (!v.is_numeric()) {
        char msg[80];
        snprintf(msg, sizeof(msg), "Type Mismatch: %s needs a number", what);
        throw std::runtime_error(msg);
    }
    // 比較は float のまま行う。先に int へ直すと、その変換自体が未定義になる。
    // 2^31 はちょうど float で表せるので、上端は「未満」で見る
    if (!(v.num_val >= -2147483648.0f && v.num_val < 2147483648.0f)) {
        char msg[80];
        snprintf(msg, sizeof(msg), "Overflow: %s is out of range", what);
        throw std::runtime_error(msg);
    }
    return (int)v.num_val;
}

// ビット演算・整数除算の被演算子を int にする
static int to_int_operand(const Value& v, const char* op) {
    if (v.type == Value::Type::STR) {
        char msg[64];
        snprintf(msg, sizeof(msg), "Type Mismatch: %s on string", op);
        throw std::runtime_error(msg);
    }
    return value_to_int(v, op);
}

// ---------------------------------------------------------
// 二項演算子は優先順位クライミングで 1 ループにまとめる。
// 以前は演算子ごとに関数を重ねて 8 段の呼び出しになっていたが、
// 単純な式でも毎回 8 段降りるのが式評価のオーバーヘッドの大半だった。
//
//   優先順位（大きいほど強く結合）: XOR < OR < AND < 比較 < +/- < MOD < \ < */
//   単項 NOT は比較より緩く AND より強い（下の parse_operand で処理）。
//   ^（べき乗・右結合）と単項 +/- は parse_power_expr / parse_factor に残す。
// ---------------------------------------------------------
static const int PREC_COMPARE = 4; // NOT の被演算子はこの強さ以上を食う

static int binop_prec(TokenType t) {
    switch (t) {
        case TokenType::XOR:    return 1;
        case TokenType::OR:     return 2;
        case TokenType::AND:    return 3;
        case TokenType::ASSIGN: case TokenType::NEQ:
        case TokenType::LT: case TokenType::GT:
        case TokenType::LTE: case TokenType::GTE: return PREC_COMPARE; // 比較
        case TokenType::PLUS: case TokenType::MINUS: return 5;
        case TokenType::MOD_OP: return 6;
        case TokenType::INTDIV: return 7;
        case TokenType::MUL: case TokenType::DIV: return 8;
        default: return 0; // 二項演算子ではない
    }
}

static Value parse_binary(const TokenList& tokens, int& pos, int min_prec);

// 被演算子: 先頭の単項 NOT（連鎖可）＋ べき乗式
static Value parse_operand(const TokenList& tokens, int& pos) {
    if (pos < tokens.size && tokens.tokens[pos].type == TokenType::NOT) {
        pos++;
        // NOT は比較より緩いので、被演算子として比較以上の強さの式を取る
        Value v = parse_binary(tokens, pos, PREC_COMPARE);
        return Value(~to_int_operand(v, "NOT"));
    }
    return parse_power_expr(tokens, pos);
}

// op を a, b に適用する。各演算子の型規則・エラーは従来どおり
static Value apply_binop(TokenType op, const Value& a, const Value& b) {
    switch (op) {
        case TokenType::MUL:
        case TokenType::DIV: {
            if (a.type == Value::Type::STR || b.type == Value::Type::STR)
                throw std::runtime_error("Type Mismatch: Cannot multiply/divide strings");
            if (op == TokenType::DIV) {
                if (b.num_val == 0.0f) throw std::runtime_error("Division by zero");
                return Value(a.num_val / b.num_val);
            }
            return Value(a.num_val * b.num_val);
        }
        case TokenType::INTDIV: {
            int d = to_int_operand(b, "\\");
            if (d == 0) throw std::runtime_error("Division by zero");
            return Value(to_int_operand(a, "\\") / d);
        }
        case TokenType::MOD_OP: {
            int d = to_int_operand(b, "MOD");
            if (d == 0) throw std::runtime_error("Division by zero");
            return Value(to_int_operand(a, "MOD") % d);
        }
        case TokenType::PLUS: {
            if (a.type == Value::Type::STR && b.type == Value::Type::STR) {
                // 文字列変数の上限は 127 文字。両辺とも上限いっぱいだと
                // 連結結果は必ず溢れるので、切り詰めを明示して組み立てる
                char buf[sizeof(a.str_val)];
                size_t la = strnlen(a.str_val, sizeof(buf) - 1);
                memcpy(buf, a.str_val, la);
                size_t lb = strnlen(b.str_val, sizeof(buf) - 1 - la);
                memcpy(buf + la, b.str_val, lb);
                buf[la + lb] = '\0';
                return Value(buf);
            }
            if (a.type != Value::Type::STR && b.type != Value::Type::STR)
                return Value(a.num_val + b.num_val);
            throw std::runtime_error("Type Mismatch: Cannot add string and number");
        }
        case TokenType::MINUS: {
            if (a.type == Value::Type::STR || b.type == Value::Type::STR)
                throw std::runtime_error("Type Mismatch: Cannot subtract strings");
            return Value(a.num_val - b.num_val);
        }
        case TokenType::AND: return Value(to_int_operand(a, "AND") & to_int_operand(b, "AND"));
        case TokenType::OR:  return Value(to_int_operand(a, "OR")  | to_int_operand(b, "OR"));
        case TokenType::XOR: return Value(to_int_operand(a, "XOR") ^ to_int_operand(b, "XOR"));
        default: { // 比較演算子（真 1 / 偽 0）
            if ((a.type == Value::Type::STR) != (b.type == Value::Type::STR))
                throw std::runtime_error("Type Mismatch: Cannot compare string and number");
            int c; // a<b:-1 a==b:0 a>b:1
            if (a.type != Value::Type::STR) {
                c = (a.num_val < b.num_val) ? -1 : (a.num_val > b.num_val) ? 1 : 0;
            } else {
                int r = strcmp(a.str_val, b.str_val);
                c = (r < 0) ? -1 : (r > 0) ? 1 : 0;
            }
            bool result = false;
            switch (op) {
                case TokenType::ASSIGN: result = (c == 0); break;
                case TokenType::NEQ:    result = (c != 0); break;
                case TokenType::LT:     result = (c < 0);  break;
                case TokenType::GT:     result = (c > 0);  break;
                case TokenType::LTE:    result = (c <= 0); break;
                case TokenType::GTE:    result = (c >= 0); break;
                default: break;
            }
            return Value(result ? 1.0f : 0.0f);
        }
    }
}

// min_prec 以上の強さの二項演算子だけを結合する（左結合）
static Value parse_binary(const TokenList& tokens, int& pos, int min_prec) {
    Value left = parse_operand(tokens, pos);
    while (pos < tokens.size) {
        TokenType op = tokens.tokens[pos].type;
        int prec = binop_prec(op);
        if (prec == 0 || prec < min_prec) break;
        pos++;
        Value right = parse_binary(tokens, pos, prec + 1);
        left = apply_binop(op, left, right);
    }
    return left;
}

// `+`/`-` の直下（比較を含まない算術式）が要る箇所向け。DATA の事前評価などが使う
Value parse_expression(const TokenList& tokens, int& pos) {
    return parse_binary(tokens, pos, 5);
}

// 式全体の入口。XOR（最弱）から降りる
Value parse_relation(const TokenList& tokens, int& pos) {
    return parse_binary(tokens, pos, 1);
}
