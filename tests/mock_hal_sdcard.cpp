#include "mock_hal_sdcard.h"
#include "hal_sdcard.h"
#include <cstdarg>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

// ---------------------------------------------------------
// ホスト用 hal_sdcard の実装（テストのビルド専用）
//
// 中身は標準ライブラリへの素通しで、以前は src/hal_sdcard.cpp の
// #else 側に置いてあったものをそのまま移してある。実機（FatFS）側は
// src/hal_sdcard.cpp に残っており、共通の hal_sdcard_resolve_path() も
// あちらにある。
//
// 移した理由は mock_hal_sdcard.h を参照。書き込みの失敗を注入できる
// ようにして、SAVE が失敗を握りつぶしていないことを確かめられるようにした。
// ---------------------------------------------------------
namespace {
int  g_writes_before_failure = -1; // -1 = 失敗させない
bool g_fail_close            = false;
int  g_write_calls           = 0;
int  g_close_calls           = 0;

// この書き込みを失敗させるか。呼ばれた回数を数えるので、毎回必ず通すこと
bool write_should_fail() {
    g_write_calls++;
    if (g_writes_before_failure < 0) return false;
    return g_write_calls > g_writes_before_failure;
}
} // namespace

namespace mock_sd {

void reset() {
    g_writes_before_failure = -1;
    g_fail_close            = false;
    g_write_calls           = 0;
    g_close_calls           = 0;
}

void fail_writes_after(int n) { g_writes_before_failure = n; }
void fail_close(bool on)      { g_fail_close = on; }
int  write_calls()            { return g_write_calls; }
int  close_calls()            { return g_close_calls; }

} // namespace mock_sd

void hal_sdcard_init() {
    // ホストでは初期化することが無い
}

void* hal_file_open(const char* path, const char* mode) {
    char resolved[256];
    hal_sdcard_resolve_path(path, resolved, sizeof(resolved));
    return fopen(resolved, mode);
}

int hal_file_close(void* file) {
    if (!file) return 0;
    g_close_calls++;
    // 注入した失敗でも、ハンドルは本当に閉じる（開きっぱなしにしない）
    bool real_failed = (fclose((FILE*)file) != 0);
    return (real_failed || g_fail_close) ? -1 : 0;
}

size_t hal_file_read(void* buffer, size_t size, size_t count, void* file) {
    if (!file) return 0;
    return fread(buffer, size, count, (FILE*)file);
}

size_t hal_file_write(const void* buffer, size_t size, size_t count, void* file) {
    if (!file) return 0;
    // 失敗させるときは実際には書かない。書いてから失敗を返すと、
    // 「失敗したのに中身はある」という実機では起きない状態になる
    if (write_should_fail()) return 0;
    return fwrite(buffer, size, count, (FILE*)file);
}

char* hal_file_gets(char* str, int n, void* file) {
    if (!file) return NULL;
    return fgets(str, n, (FILE*)file);
}

int hal_file_printf(void* file, const char* format, ...) {
    if (!file) return -1;
    if (write_should_fail()) return -1;

    va_list args;
    va_start(args, format);
    int ret = vfprintf((FILE*)file, format, args);
    va_end(args);
    return ret;
}

void* hal_dir_open(const char* path) {
    char resolved[256];
    hal_sdcard_resolve_path(path, resolved, sizeof(resolved));
    return opendir(resolved);
}

void hal_dir_close(void* dir) {
    if (dir) closedir((DIR*)dir);
}

const char* hal_dir_read(void* dir) {
    if (!dir) return NULL;

    // 実機（FatFS）側と規則を揃える: ディレクトリと隠しファイルは返さない
    while (true) {
        struct dirent* entry = readdir((DIR*)dir);
        if (!entry) return NULL;

        if (entry->d_name[0] == '.') continue; // "." ".." と隠しファイル
        if (entry->d_type == DT_DIR) continue;
        if (entry->d_type == DT_UNKNOWN) {
            // d_type が使えないファイルシステム向けの保険。
            // 名前はカレントではなく「開いたディレクトリ」からの相対なので、
            // stat ではなく fstatat でそのディレクトリを基準に見る
            struct stat st;
            int dfd = dirfd((DIR*)dir);
            if (dfd >= 0 && fstatat(dfd, entry->d_name, &st, 0) == 0
                && S_ISDIR(st.st_mode)) continue;
        }
        return entry->d_name;
    }
}

int hal_file_remove(const char* path) {
    char resolved[256];
    hal_sdcard_resolve_path(path, resolved, sizeof(resolved));
    return remove(resolved);
}

int hal_file_rename(const char* old_path, const char* new_path) {
    char resolved_old[256];
    char resolved_new[256];
    hal_sdcard_resolve_path(old_path, resolved_old, sizeof(resolved_old));
    hal_sdcard_resolve_path(new_path, resolved_new, sizeof(resolved_new));
    return rename(resolved_old, resolved_new);
}
