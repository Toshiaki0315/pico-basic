# Technology Stack: pico-basic

このプロジェクトで使用されている技術スタックと、開発環境の制約事項です。

## 1. Core Hardware
- **MCU**: Raspberry Pi Pico 2 (RP2350)
- **Architecture**: ARM Cortex-M33 (Dual-core)
- **Memory**: 520KB SRAM / 4MB External Flash (標準構成)

## 2. Programming Language & Tools
- **Language**: C++20
    - `std::vector` などの動的コンテナの使用は極力避け、`std::array` や固定長バッファを使用すること。
    - 浮動小数点演算は RP2350 のハードウェア FP ユニットを活用する。
- **SDK**: Raspberry Pi Pico SDK (Latest version)
    - `pico_stdlib`, `hardware_pio`, `hardware_dma`, `hardware_pwm` を主に使用。
- **Build System**: CMake (Minimum 3.13)
- **Compiler**: arm-none-eabi-gcc

## 3. Libraries & Dependencies
- **FatFs**: SDカードからの `LOAD/SAVE` 用（**SDIO 接続**）。この基板の配線では SPI が成立しないため SDIO 固定。理由と結線は `src/hw_config.c` を参照。
- **st7789_library**: 液晶ディスプレイ表示用（またはプロジェクトで使用中のドライバ名）。
- **Unity / GoogleTest**: `tests/` ディレクトリでの PC 上のエミュレーション実行用（TDD用）。

## 4. Hardware Mapping
ピン割り当ての**正は `src/board_config.h`** です（別ボードへの移植もこのファイルを差し替える）。
下の §7 は回路図から読み取った対応表で、`board_config.h` と一致していること。

- **標準入出力**: USB CDC（`printf` / `getchar`）。UART(GP0/GP1) は拡張コネクタに出ているが未使用。
- **SPI1**: LCD（ST7789V）
- **I2C1**: タッチ(0x1A) / RTC(0x51) / IMU(0x6B) の 3 つで共用
- **PIO**: pio0 = I2S サウンド出力、pio1 = MicroSD の SDIO
- **DMA**: サウンドが DMA_IRQ_0、SDIO が DMA_IRQ_1

## 5. Development Command Reference
エージェントが実行可能な（または提案すべき）コマンド：
- **ビルド**: `mkdir -p build && cd build && cmake .. && make`
- **テスト実行**: `cd build/tests && ctest`
- **フラッシュ**: `picotool load -x build/pico_basic.uf2`

## 6. Constraints & Guidelines
- **Heap Usage**: 原則禁止。起動時に静的にメモリを確保するスタイルを推奨。
- **スタック**: リンカが確保するのは `.stack_dummy` の 2KB（実体は SCRATCH_Y の 4KB）。
  `TokenList` は 16KB 超あるため、**自動変数にしてはならない**。必要なときは
  `src/token_pool.h` の `TokenListLease` で静的な枠を借りること。
  値で返す関数（`lex()`）も実行経路では使わず、`lex_into()` / `get_detokenized_line()` の
  書き込み先を受け取る版を使う。
- **Multicore**: Core 0 を BASIC インタプリタ、Core 1 を描画やサウンド処理に割り当てる設計を目指す。
- **Floating Point**: Hu-BASIC の仕様に合わせ、単精度/倍精度の切り替えを考慮する。

## 7. Specific Hardware Details
開発に使用するメインボードおよび周辺回路の情報です。

- **Main Board**: [Waveshare RP2350-Touch-LCD-2.8](https://www.waveshare.com/wiki/RP2350-Touch-LCD-2.8)
    - **MCU**: RP2350A (Dual-core ARM Cortex-M33 @ 150MHz)
    - **Display**: 2.8inch Touch LCD (320×240 pixels)
        - Driver IC: ST7789V
        - Interface: SPI
    - **Touch Controller**: CST328 (I2C interface)
    - **Storage**: MicroSD Card Slot (SDIO/SPI interface)
    - **Battery Management**: ETA6098 (Li-po battery header, J1)

- **Reference Documents**:
    - [Schematic (PDF)](https://files.waveshare.com/wiki/RP2350-Touch-LCD-2.8/RP2350-Touch-LCD-2.8-Schematic.pdf)
    - [Product Page (Switch Science)](https://www.switch-science.com/products/10331)

- **Key Pin Assignment（回路図 RP2350-Touch-LCD-2.8-Schematic.pdf の対応表より）**:
    - **LCD**: SCK=GP10, MOSI=GP11, MISO=GP12, CS=GP13, D/C=GP14, RST=GP15, BL=GP16
    - **Touch (CST328)**: TP_SDA=GP6, TP_SCL=GP7, TP_RST=GP17, TP_INT=GP18
    - **MicroSD (SDIO)**: SD_SCK=GP19, SD_CMD=GP20, SD_D0=GP21, D1=GP22, D2=GP23, D3=GP24
    - **I2S (PCM5101A)**: BCK=GP2, LRCK=GP3, DIN=GP4
    - **UART**: TXD=GP0, RXD=GP1
    - **Battery**: KEY_BAT=GP25, BAT_EN=GP26, **BAT_ADC=GP27 (ADC1)**
      - 分圧は VBAT --200K-- BAT_ADC --100K-- GND なので **VBAT = ADC 電圧 x 3**
      - **BAT_EN (GP26) は電池パスのラッチ制御線**。回路図より `BAT_EN=High` で NPN(T1) が導通し、P-ch MOSFET(Q1) のゲートを引き下げて VBAT→VSYS が繋がる。
        - **起動直後に High にすること**（`hal_battery_power_latch_hold()` を `main()` の先頭で呼ぶ）。立てないと USB を抜いた瞬間に電源が落ちる（実機で確認済み）
        - **Low にすると電池運用時にその場で電源が落ちる**。電源オフはこれを使う（`POWEROFF` / Key2 長押し）
        - アナログ入力に切り替えても出力が切れるため、`ADIN` の対象から外してある
    - 空き: GP5, GP8, GP9, GP28, GP29