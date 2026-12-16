#pragma once

#include "lexer.h"

/// @file token_pool.h
/// TokenList の貸し出し
///
/// `TokenList` は 16KB を超える（MAX_TOKENS_PER_LINE × MAX_TOKEN_LEN）。
/// これを自動変数にすると、インタプリタの実行経路そのものがその分だけ深くなる。
/// 実機のスタックはリンカスクリプト上 2KB（SCRATCH_Y に 4KB）しか用意されておらず、
/// 自動変数のままだと空き RAM へはみ出して動いている状態になる。はみ出した先は
/// Core 1 のスタック領域（SCRATCH_X）と重なるため、Core 1 を使い始めた時点で壊れる。
///
/// かといって必要な関数ごとに `static` を持たせると、今度は .bss が RAM に
/// 入り切らない（実測で 27KB 超過してリンクが通らなかった）。
///
/// そこで「同時に必要な数」だけを静的に確保し、借りて返す形にする。使用量は
/// POOL_SIZE で頭打ちになり、足りなくなれば黙って壊れるのではなく例外で分かる。

/// 同時に借りられる枠の数。内訳は token_pool.cpp の説明を参照
constexpr int TOKEN_POOL_SIZE = 6;

/**
 * @brief 静的な TokenList を 1 つ借りる。有効範囲を抜けると自動で返す。
 *
 * 借りられる数は POOL_SIZE。これを超えると `std::runtime_error` を投げる
 * （DEF FN の深い再帰がここで止まる）。
 */
class TokenListLease {
public:
    /// @brief 空きスロットを 1 つ確保する。空きが無ければ例外
    TokenListLease();
    ~TokenListLease();

    TokenListLease(const TokenListLease&)            = delete;
    TokenListLease& operator=(const TokenListLease&) = delete;

    /**
     * @brief 借りている入れ物
     * @return このリースが押さえているスロット
     */
    TokenList& get() { return *slot_; }

private:
    TokenList* slot_;
};

/**
 * @brief 同時に借りられる数。深い入れ子が要るのは DEF FN の再帰だけ
 * @return プールの枠数
 */
int token_pool_capacity();

/**
 * @brief いま貸し出している数（テスト用。返し忘れの検出に使う）
 * @return 使用中の枠数
 */
int token_pool_in_use();
