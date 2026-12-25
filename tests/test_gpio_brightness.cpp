#include <gtest/gtest.h>
#include "parser.h"
#include "mock_hal_display.h"
#include "lexer.h"
#include <string>
#include <cstdio>
#include <stdexcept>

class GpioBrightnessTest : public ::testing::Test {
protected:
    void SetUp() override {
        mock_hal::reset();
        clear_program();
    }

    TokenList lex_tokens(const char* input) {
        return lex(input);
    }
};

// 使うピンは基板が空けている 28 / 29（board_config.h の board_gpio_user_of）。
// 以前は 2 や 15 を書いていたが、そこは I2S と LCD の線で、
// BASIC から触らせないようにしたので今は弾かれる
TEST_F(GpioBrightnessTest, GpioOutput) {
    parse_and_execute(lex_tokens("GPIO 28, 1, 1")); // Pin 28, Mode 1 (Out), Value 1 (High)

    auto cmds = mock_hal::get_gpio_commands();
    ASSERT_EQ(cmds.size(), 1);
    EXPECT_EQ(cmds[0].pin, 28);
    EXPECT_EQ(cmds[0].mode, 1);
    EXPECT_EQ(cmds[0].value, true);
}

TEST_F(GpioBrightnessTest, GpioInputWithPullUp) {
    parse_and_execute(lex_tokens("GPIO 29, 0, 0, 1")); // Pin 29, Mode 0 (In), Pull 1 (Up)

    auto cmds = mock_hal::get_gpio_commands();
    ASSERT_EQ(cmds.size(), 1);
    EXPECT_EQ(cmds[0].pin, 29);
    EXPECT_EQ(cmds[0].mode, 0);
    EXPECT_EQ(cmds[0].pull, 1);
}

TEST_F(GpioBrightnessTest, BrightnessCommand) {
    parse_and_execute(lex_tokens("BRIGHTNESS 75"));
    
    auto levels = mock_hal::get_brightness_levels();
    ASSERT_EQ(levels.size(), 1);
    EXPECT_EQ(levels[0], 75);
}

TEST_F(GpioBrightnessTest, GpioImplicitArguments) {
    parse_and_execute(lex_tokens("GPIO 28, 0")); // Only pin and mode

    auto cmds = mock_hal::get_gpio_commands();
    ASSERT_EQ(cmds.size(), 1);
    EXPECT_EQ(cmds[0].pin, 28);
    EXPECT_EQ(cmds[0].mode, 0);
    EXPECT_EQ(cmds[0].pull, 0);
}

// ---------------------------------------------------------
// GPIO 文の引数の検査
//
// 読み出し側の PIN() / ADIN() は前から番号を見ていたが、設定して駆動する
// GPIO 文は素通しだった。範囲外は SDK に検査が無いまま io[] の配列外へ
// レジスタを書き、`1 << pin` も 32bit シフトとして未定義になる。
// 基板が使っているピンは、触っても動いているものを壊すだけ
// （とくに BAT_EN は Low で電源が落ちる）。
// ---------------------------------------------------------
// エラーは parse_and_execute が捕まえて画面に出すので、
// 投げたかどうかではなく「HAL へ届いていないこと」と出力で確かめる
void expect_gpio_rejected(const char* src, const char* expect_text) {
    mock_hal::reset();
    parse_and_execute(lex(src));
    EXPECT_EQ(mock_hal::get_gpio_commands().size(), 0u)
        << src << " が HAL まで通ってしまった";
    EXPECT_NE(mock_hal::get_raw_print_buffer().find(expect_text), std::string::npos)
        << src << " のエラーに \"" << expect_text << "\" が出ていない";
}

TEST_F(GpioBrightnessTest, OutOfRangePinIsRejected) {
    for (const char* src : {"GPIO 30, 1, 1", "GPIO 99, 1, 1", "GPIO -5, 1, 1"}) {
        expect_gpio_rejected(src, "GPIO pin must be 0 to 29");
    }
}

TEST_F(GpioBrightnessTest, BoardPinsAreRejectedAndNameTheirUser) {
    // 代表として 1 本ずつ。エラー文がそのピンの用途を名指しすること
    expect_gpio_rejected("GPIO 13, 1, 0", "the display");
    expect_gpio_rejected("GPIO 6, 1, 0",  "I2C");
    expect_gpio_rejected("GPIO 21, 1, 0", "microSD");
    expect_gpio_rejected("GPIO 25, 1, 0", "the power key");
    expect_gpio_rejected("GPIO 27, 1, 0", "battery sensing");
    expect_gpio_rejected("GPIO 2, 1, 0",  "the sound output");
}

TEST_F(GpioBrightnessTest, BatteryEnablePinIsRejected) {
    // BAT_EN を Low にすると電池駆動ではその場で電源が落ちる。
    // ADIN() は前から名指しで断っていたので、GPIO 文も揃える
    expect_gpio_rejected("GPIO 26, 1, 0", "powers the board off");
}

TEST_F(GpioBrightnessTest, BadModeAndPullAreRejected) {
    expect_gpio_rejected("GPIO 28, 2, 0",    "GPIO mode must be");
    expect_gpio_rejected("GPIO 28, 0, 0, 3", "GPIO pull must be");
}

TEST_F(GpioBrightnessTest, FreePinsStillWork) {
    // 弾きすぎていないことの確認。空きピンと、配線はあるが本実装が
    // 読んでいない割り込み線は今までどおり使える
    for (int pin : {0, 1, 5, 8, 9, 18, 28, 29}) {
        mock_hal::reset();
        char src[32];
        snprintf(src, sizeof(src), "GPIO %d, 0, 0, 1", pin);
        parse_and_execute(lex_tokens(src));
        EXPECT_EQ(mock_hal::get_raw_print_buffer(), "") << src << " が弾かれた";
        ASSERT_EQ(mock_hal::get_gpio_commands().size(), 1u) << src;
        EXPECT_EQ(mock_hal::get_gpio_commands()[0].pin, pin) << src;
    }
}
