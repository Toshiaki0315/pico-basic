#include <gtest/gtest.h>
#include "parser.h"
#include "lexer.h"
#include "token_pool.h"
#include "mock_hal_display.h"
#include <string>

// TokenList の貸し出し。
//
// TokenList は 16KB 超あり、自動変数にすると実機のスタックを踏み抜く。
// 静的な枠を借りて返す形にしてあるので、返し忘れが無いことと、
// 足りなくなったら黙って壊れずに例外になることを確かめる。

class TokenPoolTest : public ::testing::Test {
protected:
    void SetUp() override {
        clear_program();
        mock_hal::reset();
    }
};

TEST_F(TokenPoolTest, StartsEmpty) {
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, LeaseIsReturnedWhenScopeEnds) {
    {
        TokenListLease lease;
        EXPECT_EQ(token_pool_in_use(), 1);
        lex_into("PRINT 1", lease.get());
        EXPECT_GT(lease.get().size, 0);
    }
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, ExhaustionThrowsInsteadOfCorrupting) {
    // 使い切ったら黙って同じ枠を配らずに例外にする
    TokenListLease* held[32];
    int n = 0;
    EXPECT_THROW({
        while (n < 32) held[n++] = new TokenListLease();
    }, std::runtime_error);
    EXPECT_EQ(n, token_pool_capacity()) << "容量ぴったりで止まっていない";
    for (int i = 0; i < n; i++) delete held[i];
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, ProgramExecutionReturnsEveryLease) {
    // 実行経路が借りっぱなしにしていないこと
    store_line(10, lex("FOR I = 1 TO 3"));
    store_line(20, lex("PRINT I"));
    store_line(30, lex("NEXT I"));
    parse_and_execute(lex("RUN"));
    EXPECT_EQ(mock_hal::get_raw_print_buffer(), "1\n2\n3\n");
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, ErrorPathReturnsEveryLease) {
    // 例外で抜けても枠が戻ること（借りっぱなしだと次第に使えなくなる）
    store_line(10, lex("X = 1 / 0"));
    parse_and_execute(lex("RUN"));
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, DeepFnRecursionStopsWithAClearMessage) {
    // 枠切れの前に FN 向けの文言で止まる
    store_line(10, lex("DEF FNR(X) = FNR(X-1)"));
    store_line(20, lex("PRINT FNR(5)"));
    parse_and_execute(lex("RUN"));
    EXPECT_NE(mock_hal::get_raw_print_buffer().find("FN recursion too deep"), std::string::npos)
        << mock_hal::get_raw_print_buffer();
    EXPECT_EQ(token_pool_in_use(), 0);
}

TEST_F(TokenPoolTest, SaveAndLoadReturnEveryLease) {
    store_line(10, lex("PRINT \"POOL\""));
    parse_and_execute(lex("SAVE \"POOL.BAS\""));
    parse_and_execute(lex("NEW"));
    parse_and_execute(lex("LOAD \"POOL.BAS\""));
    EXPECT_EQ(token_pool_in_use(), 0);
    mock_hal::reset();
    parse_and_execute(lex("RUN"));
    EXPECT_EQ(mock_hal::get_raw_print_buffer(), "POOL\n");
}

// =============================================================
// 細かい堅さの確認（レビューで挙がったもの）
// =============================================================

class RobustnessTest : public ::testing::Test {
protected:
    void SetUp() override { clear_program(); mock_hal::reset(); }
    std::string eval(const char* expr) {
        mock_hal::reset();
        std::string cmd = std::string("PRINT ") + expr;
        parse_and_execute(lex(cmd.c_str()));
        return mock_hal::get_raw_print_buffer();
    }
};

TEST_F(RobustnessTest, IntegerLiteralUpperBound) {
    // 2147483647.0f は float では 2^31 に丸まるため、上端の判定に使うと
    // 2147483648 まで整数とみなして int へ落ちる（範囲外で未定義）
    EXPECT_EQ(eval("2147483647"), "2147483647\n");
    EXPECT_EQ(eval("2147483648"), "2.14748e+09\n") << "int に収まらない値を整数として扱っている";
    EXPECT_EQ(eval("3000000000"), "3e+09\n");
}

TEST_F(RobustnessTest, CorruptStringPointerDoesNotReadOutOfMemory) {
    // POKE は論理メモリを自由に書けるので、文字列の格納先ポインタも壊せる。
    // 壊れたポインタで 64KB の外を読まないこと（変数スロット 0 の +10/+11）
    parse_and_execute(lex("A$ = \"X\""));
    parse_and_execute(lex("POKE &H600A, &HFF"));
    parse_and_execute(lex("POKE &H600B, &HFF"));
    mock_hal::reset();
    parse_and_execute(lex("PRINT A$"));
    EXPECT_EQ(mock_hal::get_raw_print_buffer(), "\n") << "壊れたポインタから読み出している";
}

TEST_F(RobustnessTest, ExponentLiteralsEvaluateAsReals) {
    // strtol は 'E' で止まるので、指数部を見落とすと 1E30 が 1 になる
    EXPECT_EQ(eval("1E3"), "1000\n");
    EXPECT_EQ(eval("1.5E3"), "1500\n");
    EXPECT_EQ(eval("2E-2"), "0.02\n");
    EXPECT_NE(eval("1E30"), "1\n") << "指数部を読み落として 1 になっている";
    // 指数つきでも範囲外は弾く（value_to_int）
    mock_hal::reset();
    parse_and_execute(lex("COLOR 1E30"));
    EXPECT_NE(mock_hal::get_raw_print_buffer().find("Overflow"), std::string::npos);
}
