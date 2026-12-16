#include "token_pool.h"
#include <stdexcept>

// 同時に必要な数の見積もり（なぜこの数か）:
//   1. REPL が読み取った 1 行（実行中ずっと生きている）
//   2. 実行中の行（run_loop）。RUN の先読み・LIST・RENUM など、
//      run_loop と同時に走らないものはこの枠を使い回す
//   3. 文の実行が必要とする枠（SAVE / LOAD / WHILE の WEND 探し）
//   4. LOAD だけは 2 枚要る（行全体と、行番号を外した残り）
//   5-6. DEF FN の再帰ぶんの余裕
//
// 1 枚 16KB 超なので、増やすときは .bss が RAM に収まるか確かめること。
static constexpr int POOL_SIZE = TOKEN_POOL_SIZE;

static TokenList pool[POOL_SIZE];
static bool      pool_used[POOL_SIZE];
static int       pool_in_use = 0;

int token_pool_capacity() { return POOL_SIZE; }
int token_pool_in_use()   { return pool_in_use; }

TokenListLease::TokenListLease() : slot_(nullptr) {
    for (int i = 0; i < POOL_SIZE; i++) {
        if (pool_used[i]) continue;
        pool_used[i] = true;
        pool_in_use++;
        slot_ = &pool[i];
        slot_->size = 0;
        return;
    }
    // ここに来るのは入れ子が深すぎるとき。実質 DEF FN の再帰しかない
    throw std::runtime_error("Out of Memory: expression nested too deeply");
}

TokenListLease::~TokenListLease() {
    if (!slot_) return;
    int index = (int)(slot_ - pool);
    pool_used[index] = false;
    pool_in_use--;
}
