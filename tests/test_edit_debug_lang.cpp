#include <gtest/gtest.h>
#include "parser.h"
#include "parser_internal.h"
#include "lexer.h"
#include "mock_hal_display.h"
#include <string>

// 編集系（RENUM / LIST 範囲 / DELETE）・デバッグ系（CONT / TRON）・
// 言語系（WHILE/WEND / PRINT USING / ON ERROR）

class EditDebugLangTest : public ::testing::Test {
protected:
    void SetUp() override {
        parse_and_execute(lex("NEW"));
        trace_enabled = false;
        mock_hal::reset();
    }
    void run(const char* line) { parse_and_execute(lex(line)); }
    std::string out() { return mock_hal::get_raw_print_buffer(); }
};

// --- LIST 範囲 --------------------------------------------------------
TEST_F(EditDebugLangTest, ListRange) {
    store_line(10, lex("PRINT 1"));
    store_line(20, lex("PRINT 2"));
    store_line(30, lex("PRINT 3"));
    mock_hal::reset();
    run("LIST 20-30");
    EXPECT_EQ(out().find("10 PRINT"), std::string::npos);
    EXPECT_NE(out().find("20 PRINT"), std::string::npos);
    EXPECT_NE(out().find("30 PRINT"), std::string::npos);
    mock_hal::reset();
    run("LIST 20");
    EXPECT_NE(out().find("20 PRINT"), std::string::npos);
    EXPECT_EQ(out().find("30 PRINT"), std::string::npos);
}

// --- DELETE -----------------------------------------------------------
TEST_F(EditDebugLangTest, DeleteRange) {
    store_line(10, lex("PRINT 1"));
    store_line(20, lex("PRINT 2"));
    store_line(30, lex("PRINT 3"));
    run("DELETE 15-25");
    mock_hal::reset();
    run("LIST");
    EXPECT_NE(out().find("10 PRINT"), std::string::npos);
    EXPECT_EQ(out().find("20 PRINT"), std::string::npos);
    EXPECT_NE(out().find("30 PRINT"), std::string::npos);
}

// --- RENUM ------------------------------------------------------------
TEST_F(EditDebugLangTest, RenumRewritesTargets) {
    store_line(5,  lex("GOTO 30"));
    store_line(10, lex("IF A=1 THEN 40 ELSE 30"));
    store_line(30, lex("ON X GOSUB 5, 10, 40"));
    store_line(40, lex("GOSUB 5"));
    run("RENUM 100, 10");
    mock_hal::reset();
    run("LIST");
    std::string s = out();
    EXPECT_NE(s.find("100 GOTO 120"), std::string::npos) << s;
    EXPECT_NE(s.find("110 IF A = 1 THEN 130 ELSE 120"), std::string::npos) << s;
    EXPECT_NE(s.find("120 ON X GOSUB 100 , 110 , 130"), std::string::npos) << s;
    EXPECT_NE(s.find("130 GOSUB 100"), std::string::npos) << s;
}

TEST_F(EditDebugLangTest, RenumProgramStillRuns) {
    store_line(10, lex("GOSUB 30"));
    store_line(20, lex("PRINT \"MAIN\" : END"));
    store_line(30, lex("PRINT \"SUB\" : RETURN"));
    run("RENUM 100, 5");
    mock_hal::reset();
    run("RUN");
    EXPECT_EQ(out(), "SUB\nMAIN\n");
}

// --- CONT / STOP ------------------------------------------------------
TEST_F(EditDebugLangTest, ContAfterStop) {
    store_line(10, lex("PRINT \"A\""));
    store_line(20, lex("STOP"));
    store_line(30, lex("PRINT \"B\""));
    run("RUN");
    EXPECT_NE(out().find("A\n"), std::string::npos);
    EXPECT_NE(out().find("Break in 20"), std::string::npos);
    mock_hal::reset();
    run("CONT");
    EXPECT_EQ(out(), "B\n");
}

TEST_F(EditDebugLangTest, ContResumesSameLine) {
    store_line(10, lex("STOP : PRINT \"AFTER\""));
    run("RUN");
    mock_hal::reset();
    run("CONT");
    EXPECT_EQ(out(), "AFTER\n"); // STOP の直後の文から再開する
}

TEST_F(EditDebugLangTest, CantContinueCases) {
    mock_hal::reset();
    run("CONT"); // 何も実行していない
    EXPECT_NE(out().find("Can't continue"), std::string::npos);

    store_line(10, lex("STOP"));
    store_line(20, lex("PRINT 1"));
    run("RUN");
    store_line(15, lex("REM edit")); // 編集すると再開不可
    mock_hal::reset();
    run("CONT");
    EXPECT_NE(out().find("Can't continue"), std::string::npos);
}

// --- TRON / TROFF -----------------------------------------------------
TEST_F(EditDebugLangTest, TraceOutput) {
    store_line(10, lex("A=1"));
    store_line(20, lex("PRINT A"));
    run("TRON");
    mock_hal::reset();
    run("RUN");
    EXPECT_NE(out().find("[10][20]"), std::string::npos) << out();
    run("TROFF");
    mock_hal::reset();
    run("RUN");
    EXPECT_EQ(out().find("[10]"), std::string::npos);
}

// --- WHILE / WEND -----------------------------------------------------
TEST_F(EditDebugLangTest, WhileLoop) {
    store_line(10, lex("I=0"));
    store_line(20, lex("WHILE I<3"));
    store_line(30, lex("I=I+1 : PRINT I"));
    store_line(40, lex("WEND"));
    store_line(50, lex("PRINT \"done\""));
    run("RUN");
    EXPECT_EQ(out(), "1\n2\n3\ndone\n");
}

TEST_F(EditDebugLangTest, WhileFalseSkipsBody) {
    store_line(10, lex("WHILE 0"));
    store_line(20, lex("PRINT \"never\""));
    store_line(30, lex("WEND"));
    store_line(40, lex("PRINT \"done\""));
    run("RUN");
    EXPECT_EQ(out(), "done\n");
}

TEST_F(EditDebugLangTest, WhileNested) {
    store_line(10, lex("A=0"));
    store_line(20, lex("WHILE A<2"));
    store_line(30, lex("A=A+1 : B=0"));
    store_line(40, lex("WHILE B<2"));
    store_line(50, lex("B=B+1 : PRINT A*10+B"));
    store_line(60, lex("WEND"));
    store_line(70, lex("WEND"));
    run("RUN");
    EXPECT_EQ(out(), "11\n12\n21\n22\n");
}

TEST_F(EditDebugLangTest, WhileSingleLine) {
    store_line(10, lex("I=0"));
    store_line(20, lex("WHILE I<3 : I=I+1 : PRINT I : WEND"));
    run("RUN");
    EXPECT_EQ(out(), "1\n2\n3\n");
}

TEST_F(EditDebugLangTest, WendWithoutWhileErrors) {
    store_line(10, lex("WEND"));
    run("RUN");
    EXPECT_NE(out().find("WEND without WHILE"), std::string::npos);
}

// --- PRINT USING ------------------------------------------------------
TEST_F(EditDebugLangTest, PrintUsingNumeric) {
    run("PRINT USING \"###.##\"; 3.14159");
    EXPECT_EQ(out(), "  3.14\n");
}

TEST_F(EditDebugLangTest, PrintUsingLiteralsAndMulti) {
    run("PRINT USING \"# + # = #\"; 1; 2; 3");
    EXPECT_EQ(out(), "1 + 2 = 3\n");
}

TEST_F(EditDebugLangTest, PrintUsingStringFields) {
    run("PRINT USING \"[&] [!]\"; \"ABC\"; \"XYZ\"");
    EXPECT_EQ(out(), "[ABC] [X]\n");
}

TEST_F(EditDebugLangTest, PrintUsingOverflowMarker) {
    run("PRINT USING \"###\"; 12345");
    EXPECT_NE(out().find("%"), std::string::npos);
}

TEST_F(EditDebugLangTest, PrintUsingFormatRepeats) {
    run("PRINT USING \"##:\"; 1; 2");
    EXPECT_EQ(out(), " 1: 2:\n");
}

// --- ON ERROR / RESUME / ERR / ERL -----------------------------------
TEST_F(EditDebugLangTest, OnErrorCatchesAndResumeNext) {
    store_line(10, lex("ON ERROR GOTO 100"));
    store_line(20, lex("X = 5 / 0"));
    store_line(30, lex("PRINT \"next\" : END"));
    store_line(100, lex("PRINT \"ERR=\"; ERR; \" ERL=\"; ERL"));
    store_line(110, lex("RESUME NEXT"));
    run("RUN");
    EXPECT_EQ(out(), "ERR=11 ERL=20\nnext\n");
}

TEST_F(EditDebugLangTest, ResumeToLine) {
    store_line(10, lex("ON ERROR GOTO 100"));
    store_line(20, lex("GOTO 9999"));
    store_line(30, lex("PRINT \"no\""));
    store_line(40, lex("PRINT \"recovered\" : END"));
    store_line(100, lex("RESUME 40"));
    run("RUN");
    EXPECT_EQ(out(), "recovered\n");
}

TEST_F(EditDebugLangTest, ErrorInsideHandlerReported) {
    store_line(10, lex("ON ERROR GOTO 100"));
    store_line(20, lex("X = 5 / 0"));
    store_line(100, lex("Y = 1 / 0"));
    run("RUN");
    EXPECT_NE(out().find("Error"), std::string::npos);
    EXPECT_NE(out().find("line 100"), std::string::npos);
}

TEST_F(EditDebugLangTest, OnErrorGotoZeroDisables) {
    store_line(10, lex("ON ERROR GOTO 100"));
    store_line(20, lex("ON ERROR GOTO 0"));
    store_line(30, lex("X = 5 / 0"));
    store_line(100, lex("PRINT \"handler\" : END"));
    run("RUN");
    EXPECT_EQ(out().find("handler"), std::string::npos);
    EXPECT_NE(out().find("Division by zero"), std::string::npos);
}

// --- 1 行の格納と読み戻し（中間コード）---------------------------------
//
// プログラムの行は「型 1 + 長さ 1 + 本文」の中間コードで論理メモリに置かれる。
// 本文を持つトークンは 2 バイト余計に使うので、短いトークンが並ぶ行の中間
// コードは元の行より長くなる。ここが 3 つ壊れていた:
//   - 書き込み側が長さを確かめずに 256 バイトのスタック配列へ書いていた
//   - 読み出し側が本文を 64 バイトで切り詰めていた
//   - しかも切り詰めた長さだけ読み位置を進めていて、残りが次のトークンに化けた

// 数値を並べた 1 行。REPL に打てる長さ（255 文字）でスタックを踏み抜いていた
TEST_F(EditDebugLangTest, LongLineOfShortTokensIsStoredAndListedBack) {
    std::string src = "10 PRINT";
    for (int i = 0; i < 90; i++) src += " 1";
    ASSERT_LE(src.size(), (size_t)255) << "REPL に打てる長さであること";

    run(src.c_str());
    mock_hal::reset();
    run("LIST");
    EXPECT_EQ(out(), src + "\n") << out();
}

// 64 文字を超える文字列リテラルは、格納すると本文が切れたうえに以降が
// トークンとして誤読され、実行時に構文エラーになっていた
TEST_F(EditDebugLangTest, LongStringLiteralSurvivesBeingStored) {
    std::string lit(100, 'X');
    run(("10 PRINT \"" + lit + "\"").c_str());
    mock_hal::reset();
    run("RUN");
    EXPECT_EQ(out(), lit + "\n") << out();
}

// 64 文字を超える REM も同じ経路。行末までがコメントなので影響が出やすい
TEST_F(EditDebugLangTest, LongRemCommentSurvivesBeingStored) {
    std::string body(100, 'Z');
    run(("10 REM " + body).c_str());
    run("20 PRINT \"AFTER\"");
    mock_hal::reset();
    run("LIST");
    EXPECT_EQ(out(), "10 REM " + body + "\n20 PRINT \"AFTER\"\n") << out();
}

// 中間コードに収まらない行は、踏み抜かずに断る。
// lex 自体に 255 文字の制限は無いので、ここは字句解析を直接使って作る
TEST_F(EditDebugLangTest, LineTooLongForTheCodeBufferIsRefused) {
    std::string chunk(127, 'X');
    std::string src = "10";
    for (int i = 0; i < 12; i++) src += " \"" + chunk + "\"";

    mock_hal::reset();
    run(src.c_str());
    EXPECT_NE(out().find("Line too long"), std::string::npos) << out();
}

// 短い行はこれまでどおり最後まで出る
TEST_F(EditDebugLangTest, ListStillPrintsShortLinesInFull) {
    run("10 PRINT \"HELLO\" : REM NOTE");
    mock_hal::reset();
    run("LIST");
    EXPECT_EQ(out(), "10 PRINT \"HELLO\" : REM NOTE\n") << out();
}

// =============================================================
// LIST / SAVE が命令を落とさないこと
//
// token_type_to_string() に載っていない命令は本文が空になり、LIST から
// 消えるだけでなく SAVE したファイルからも消える（LOAD すると戻らない）。
// 表の網羅をキーワード表と突き合わせて機械的に確かめる。
// =============================================================

TEST_F(EditDebugLangTest, EveryKeywordRendersBackToSource) {
    for (int i = 0; i < keyword_count(); i++) {
        TokenType ty = keyword_type(i);
        const char* rendered = token_type_to_string(ty);
        EXPECT_STRNE(rendered, "")
            << "キーワード '" << keyword_name(i)
            << "' が token_type_to_string() に無い。LIST と SAVE で消える";
    }
}

TEST_F(EditDebugLangTest, LocateSurvivesListRoundTrip) {
    run("10 LOCATE 5, 5");
    mock_hal::reset();
    run("LIST");
    EXPECT_EQ(out(), "10 LOCATE 5 , 5\n");
}

TEST_F(EditDebugLangTest, FileCommandsSurviveListRoundTrip) {
    run("10 BRIGHTNESS 50");
    run("20 KILL \"A.BAS\"");
    run("30 NAME \"A.BAS\" AS \"B.BAS\"");
    mock_hal::reset();
    run("LIST");
    std::string s = out();
    EXPECT_NE(s.find("BRIGHTNESS"), std::string::npos) << s;
    EXPECT_NE(s.find("KILL"), std::string::npos) << s;
    EXPECT_NE(s.find("NAME"), std::string::npos) << s;
    EXPECT_NE(s.find("AS"), std::string::npos) << s;
}

// =============================================================
// RENUM が RESUME の飛び先も書き換えること
// =============================================================

TEST_F(EditDebugLangTest, RenumRewritesResumeTarget) {
    run("5 ON ERROR GOTO 9");
    run("7 PRINT 1");
    run("9 RESUME 7");
    run("RENUM");          // 5,7,9 -> 10,20,30
    mock_hal::reset();
    run("LIST");
    std::string s = out();
    EXPECT_NE(s.find("30 RESUME 20"), std::string::npos)
        << "RESUME の飛び先が古い行番号のまま: " << s;
}
