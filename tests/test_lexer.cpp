#include <gtest/gtest.h>
#include "lexer.h"
#include <cstring>

class LexerTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(LexerTest, ParseNumber) {
    TokenList tokens = lex("123.45");
    ASSERT_GE(tokens.size, 2); // NUMBER, EOF
    EXPECT_EQ(tokens.tokens[0].type, TokenType::NUMBER);
    EXPECT_STREQ(tokens.tokens[0].text, "123.45");
    EXPECT_EQ(tokens.tokens[1].type, TokenType::END_OF_FILE);
}

TEST_F(LexerTest, ParsePrintStatement) {
    TokenList tokens = lex("PRINT A");
    ASSERT_GE(tokens.size, 3); // PRINT, A, EOF
    EXPECT_EQ(tokens.tokens[0].type, TokenType::PRINT);
    EXPECT_STREQ(tokens.tokens[0].text, "PRINT");
    
    EXPECT_EQ(tokens.tokens[1].type, TokenType::IDENTIFIER);
    EXPECT_STREQ(tokens.tokens[1].text, "A");
    
    EXPECT_EQ(tokens.tokens[2].type, TokenType::END_OF_FILE);
}

TEST_F(LexerTest, ParseLetAssignment) {
    TokenList tokens1 = lex("LET A = 10");
    ASSERT_GE(tokens1.size, 5);
    EXPECT_EQ(tokens1.tokens[0].type, TokenType::LET);
    EXPECT_EQ(tokens1.tokens[1].type, TokenType::IDENTIFIER);
    EXPECT_EQ(tokens1.tokens[2].type, TokenType::ASSIGN);
    EXPECT_EQ(tokens1.tokens[3].type, TokenType::NUMBER);

    TokenList tokens2 = lex("A = 10");
    ASSERT_GE(tokens2.size, 4);
    EXPECT_EQ(tokens2.tokens[0].type, TokenType::IDENTIFIER);
    EXPECT_EQ(tokens2.tokens[1].type, TokenType::ASSIGN);
    EXPECT_EQ(tokens2.tokens[2].type, TokenType::NUMBER);
}

TEST_F(LexerTest, ParseMathOperators) {
    TokenList tokens = lex("1 + 2 * ( 3 - 4 ) / 5");
    // Expected: NUM, PLUS, NUM, MUL, LPAREN, NUM, MINUS, NUM, RPAREN, DIV, NUM, EOF (12)
    ASSERT_GE(tokens.size, 12);
    EXPECT_EQ(tokens.tokens[0].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[1].type, TokenType::PLUS);
    EXPECT_EQ(tokens.tokens[2].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[3].type, TokenType::MUL);
    EXPECT_EQ(tokens.tokens[4].type, TokenType::LPAREN);
    EXPECT_EQ(tokens.tokens[5].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[6].type, TokenType::MINUS);
    EXPECT_EQ(tokens.tokens[7].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[8].type, TokenType::RPAREN);
    EXPECT_EQ(tokens.tokens[9].type, TokenType::DIV);
    EXPECT_EQ(tokens.tokens[10].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[11].type, TokenType::END_OF_FILE);
}

TEST_F(LexerTest, ParsePowerOperator) {
    TokenList tokens = lex("2 ^ 3");
    ASSERT_GE(tokens.size, 4);
    EXPECT_EQ(tokens.tokens[0].type, TokenType::NUMBER);
    EXPECT_EQ(tokens.tokens[1].type, TokenType::POWER);
    EXPECT_EQ(tokens.tokens[2].type, TokenType::NUMBER);
}

TEST_F(LexerTest, VariableNameRules) {
    EXPECT_NO_THROW(lex("A = 1"));
    EXPECT_NO_THROW(lex("Z9 = 2"));
    EXPECT_NO_THROW(lex("B$ = \"X\""));
    EXPECT_NO_THROW(lex("C1% = 3"));

    // pico-basic は Hu-BASIC の最短名に加え、長い識別子も字句として受理する
    EXPECT_NO_THROW(lex("AA = 1"));
    EXPECT_NO_THROW(lex("A12 = 1"));
    EXPECT_NO_THROW(lex("LONGVAR = 1"));
}

// ---------------------------------------------------------
// 指数表記のリテラル
//
// 取り込む前は `1E30` が数値 `1` と変数 `E30` に割れていた。式としては
// 並べただけなので構文エラーになるか、`COLOR 1E30` のように後ろが捨てられて
// 黙って `COLOR 1` になるかのどちらかだった。
// ---------------------------------------------------------
TEST(LexerExponentTest, ExponentIsOneNumberToken) {
    for (const char* src : {"1E30", "1e30", "1.5E-3", "2E+8", "0.5e7"}) {
        TokenList t = lex(src);
        ASSERT_GE(t.size, 2) << src;
        EXPECT_EQ(t.tokens[0].type, TokenType::NUMBER) << src;
        EXPECT_STREQ(t.tokens[0].text, src) << src;
        EXPECT_EQ(t.tokens[1].type, TokenType::END_OF_FILE) << src;
    }
}

TEST(LexerExponentTest, IncompleteExponentIsLeftAlone) {
    // 指数部に数字が続かないものは今までどおり数値と識別子に分かれる。
    // `E` 以降を巻き込むと、別の語を数値に取り込んでしまう
    TokenList t = lex("1E");
    ASSERT_GE(t.size, 3);
    EXPECT_EQ(t.tokens[0].type, TokenType::NUMBER);
    EXPECT_STREQ(t.tokens[0].text, "1");
    EXPECT_EQ(t.tokens[1].type, TokenType::IDENTIFIER);
    EXPECT_STREQ(t.tokens[1].text, "E");

    TokenList t2 = lex("1E+");
    ASSERT_GE(t2.size, 4);
    EXPECT_EQ(t2.tokens[0].type, TokenType::NUMBER);
    EXPECT_STREQ(t2.tokens[0].text, "1");
    EXPECT_EQ(t2.tokens[1].type, TokenType::IDENTIFIER);
    EXPECT_EQ(t2.tokens[2].type, TokenType::PLUS);
}

TEST(LexerExponentTest, HexLiteralsAreUnaffected) {
    // &H1E の E は指数部ではない（&-リテラルは別経路で読む）
    TokenList t = lex("&H1E");
    ASSERT_GE(t.size, 2);
    EXPECT_EQ(t.tokens[0].type, TokenType::NUMBER);
    EXPECT_STREQ(t.tokens[0].text, "&H1E");
}
