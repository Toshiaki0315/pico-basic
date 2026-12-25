#pragma once
#include <cstdint>

// ---------------------------------------------------------
// ボードの配線定義
//
// **別の RP2350 ボードへ移植するときは、原則このファイルだけを差し替える。**
//
// ここに置くのは「基板の配線」だけ。チップ固有のレジスタ定義（CST328 /
// QMI8658 / PCF85063A のレジスタ番号やビット位置）は各 hal_*.cpp に残してある。
// チップが変わればドライバごと差し替えることになり、配線表に混ぜても
// 使い回せないため。
//
// ピン番号は constexpr で置く（コーディング標準 §3）。マクロのままだと型が
// 付かず、誤って別の意味の数と混ぜても何も言われないため。
// SPI / I2C のインスタンスだけはマクロで残してある。spi1 / i2c1 は SDK が
// レジスタのアドレスをポインタへキャストしたもので、constexpr にできない。
//
// 現在の対象: Waveshare RP2350-Touch-LCD-2.8
// ピン割り当ては公式回路図のネットリストで確認済み。
// ---------------------------------------------------------

constexpr const char* BOARD_NAME = "Waveshare RP2350-Touch-LCD-2.8";

// ---- LCD（ST7789V / SPI）----
#define BOARD_LCD_SPI spi1 // ポインタキャストなのでマクロ（上の説明を参照）
constexpr int BOARD_LCD_MOSI   = 11;
constexpr int BOARD_LCD_MISO   = 12;
constexpr int BOARD_LCD_SCK    = 10;
constexpr int BOARD_LCD_CS     = 13;
constexpr int BOARD_LCD_DC     = 14;
constexpr int BOARD_LCD_RST    = 15;
constexpr int BOARD_LCD_BL     = 16;  // バックライト（PWM で調光）
constexpr int BOARD_LCD_WIDTH  = 320; // 横向きで使用
constexpr int BOARD_LCD_HEIGHT = 240;

// ---- I2C（タッチ・IMU・RTC が 1 本のバスを共用）----
// アドレスが違うので競合しない: タッチ 0x1A / RTC 0x51 / IMU 0x6B
#define BOARD_I2C i2c1 // ポインタキャストなのでマクロ（上の説明を参照）
constexpr int      BOARD_I2C_SDA  = 6;
constexpr int      BOARD_I2C_SCL  = 7;
constexpr uint32_t BOARD_I2C_BAUD = 400 * 1000;

constexpr int BOARD_TP_RST   = 17; // タッチ（CST328）のリセット
constexpr int BOARD_TP_INT   = 18; // 同 割り込み。本実装はポーリングなので未使用
constexpr int BOARD_IMU_INT1 = 8;  // IMU（QMI8658）の割り込み。未使用
constexpr int BOARD_IMU_INT2 = 9;
constexpr int BOARD_RTC_INT  = 5;  // RTC（PCF85063A）の割り込み。未使用

// ---- I2S サウンド（PCM5101A + APA2068）----
constexpr int BOARD_I2S_BCK  = 2;
constexpr int BOARD_I2S_LRCK = 3;
constexpr int BOARD_I2S_DIN  = 4;

// ---- バッテリ ----
// VBAT --[R1 200K]--+-- BAT_ADC --[R4 100K]-- GND
// ADC が見るのは VBAT の 1/3 なので、読み値を 3 倍して VBAT を得る
constexpr int   BOARD_BAT_ADC_GPIO  = 27;
constexpr int   BOARD_BAT_ADC_INPUT = 1; // RP2350: GPIO26=0 / 27=1 / 28=2 / 29=3
constexpr float BOARD_BAT_DIVIDER   = 3.0f;
// 電池パスのラッチ制御線。**High で電池パスが開く**（hal_battery.h に回路の説明）。
// 起動時に High にしないと、USB を抜いた瞬間に電源が落ちる。
// アナログ入力に切り替えると出力が切れて電源が落ちるので ADIN の対象外にしてある
constexpr int BOARD_BAT_EN_GPIO = 26;
// 電源ボタン Key2（KEY_BAT）。3V3 に R8 10K でプルアップ、押すと GND。
// 押すと Q1 のゲートを直接引き下げるので、電源を入れる側はハードだけで完結する
constexpr int BOARD_KEY_GPIO = 25;

// ---- 拡張コネクタに出ている未使用ピン（ADIN / PIN で使える）----
constexpr int BOARD_FREE_GPIO_A = 28; // ADC2
constexpr int BOARD_FREE_GPIO_B = 29; // ADC3

// ---- ADC 共通 ----
constexpr float BOARD_ADC_VREF = 3.3f;    // 3V3 レギュレータ
constexpr float BOARD_ADC_MAX  = 4095.0f; // 12bit

// ---- MicroSD ----
// 配線の都合で SPI が使えず SDIO 固定。理由と結線は src/hw_config.c を参照。
// ビルド時の切り替えに使う想定なのでこれはマクロのまま
#define BOARD_SD_USES_SDIO 1
// SDIO の 6 本。実体の設定は hw_config.c にあり（ライブラリへ渡す構造体のため）、
// ここは「この範囲は基板が使っている」と言うためだけに置いてある。
// CLK=19 / CMD=20 / D0=21 / D1=22 / D2=23 / D3=24 と連続している
constexpr int BOARD_SD_GPIO_FIRST = 19;
constexpr int BOARD_SD_GPIO_LAST  = 24;

// ---------------------------------------------------------
// BASIC の GPIO 文が触ってよいピン
//
// RP2350A（QFN-60）の GPIO は 0-29。SDK の引数検査は既定で無効なので、
// 範囲外を渡すと gpio_set_function が io[] の配列外へレジスタを書き、
// gpio_put の `1 << pin` も 32bit シフトとして未定義になる（実測では
// `GPIO 99` が GPIO 3 を動かした）。渡す前にここで止める。
//
// この基板は 30 本のうちほとんどを周辺機器へ配ってある（上の表）。そこを
// BASIC から入出力に設定し直しても、動いている画面やカードを壊すだけで
// 得るものが無い。とりわけ BAT_EN(26) を Low にすると、電池駆動では
// その場で電源が落ちる。
//
// 自由に使えるのは 0 / 1 と 28 / 29、それに基板上は配線されているが
// 本実装が読んでいない割り込み線（5 / 8 / 9 / 18）。
// ---------------------------------------------------------
constexpr int BOARD_GPIO_MAX = 29;

/**
 * @brief このピンを基板の何が使っているか
 * @param pin GPIO 番号（範囲の確認は呼び出し側で済ませておくこと）
 * @return 使用中ならその名前、BASIC が自由に使ってよいなら nullptr
 */
inline const char* board_gpio_user_of(int pin) {
    if (pin >= BOARD_SD_GPIO_FIRST && pin <= BOARD_SD_GPIO_LAST) return "microSD";
    switch (pin) {
        case BOARD_I2S_BCK:
        case BOARD_I2S_LRCK:
        case BOARD_I2S_DIN:      return "the sound output";
        case BOARD_I2C_SDA:
        case BOARD_I2C_SCL:      return "I2C (touch, IMU and clock)";
        case BOARD_LCD_SCK:
        case BOARD_LCD_MOSI:
        case BOARD_LCD_MISO:
        case BOARD_LCD_CS:
        case BOARD_LCD_DC:
        case BOARD_LCD_RST:
        case BOARD_LCD_BL:       return "the display";
        case BOARD_TP_RST:       return "the touch panel";
        case BOARD_KEY_GPIO:     return "the power key";
        case BOARD_BAT_ADC_GPIO: return "battery sensing";
        case BOARD_BAT_EN_GPIO:  return "BAT_EN, and driving it low powers the board off";
        default:                 return nullptr;
    }
}
