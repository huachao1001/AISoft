// archive7z 的内核层：7-Zip + 进程内会话管理。
//
// ── 为什么是 C ABI 而不是 C++ 类 ──
//
// 这一层原本是 `AiZipKernel.dll` 的导出面，调用方是 AiPy 脚本经 `os.dll`
// 按函数指针调用。现在它被静态编进 `archive7z.pylib`，上层是 C++ 的
// `AIPY_PYLIB_FUNCTION` 包装（每个函数一个 fn_*.cpp）。
//
// C ABI 仍然保留，理由换了但仍然成立：这个头是**会话层的契约**，与
// `aipy::Value` 无关。保持扁平签名让「会话怎么推进」与「脚本看到什么」
// 能分开演进——脚本层要改返回形态时不必动这 800 行内核。
//
// ── 为什么全部返回 int，错误另走一个出口 ──
//
// 「返回 `char*`、调用方用完再还回来」要求两边对「谁分配、谁释放」达成
// 一致，而那正是跨模块最容易崩的一类约定。所以这里一律返回 `1 成功 /
// 0 失败`，失败原因从 `aizip_error()` 取——它返回一片库内部的静态缓冲，
// 下次调用前一直有效，调用方不需要也不允许释放。
//
// ── 为什么没有结构体入参 ──
//
// 会话被拆成「建会话 → 设若干参数 → 反复 step 推进」。每个 setter 只收
// 一个标量或字符串，这样加参数不必改已有函数签名。
//
// ── 为什么不需要 dllexport ──
//
// 这是静态库的一部分（编进 `archive7z.pylib`），不是 DLL。导出面由
// `AIPY_PYLIB_FUNCTION` 决定，这个头里的函数只在本库内部链接。
#pragma once

#ifdef _WIN32
#define AIZIP_API
#else
#define AIZIP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ── 错误 ──
// 最近一次失败的可读原因（UTF-8 编码的宽字符串）；没有失败时是空串。
// 指向库内部缓冲，调用方不释放。
AIZIP_API const wchar_t* aizip_error(void);

// 内核版本，宿主自检「装的是不是预期的那份」用。
AIZIP_API const wchar_t* aizip_version(void);

// ── 打开 ──
// 成功返回 1 并写出 outArchive；失败返回 0（原因见 aizip_error）。
// password 可以为空串/null，此时遇到加密数据会失败并置 aizip_needs_password。
AIZIP_API int aizip_open(const wchar_t* path, const wchar_t* password,
                         void** outArchive);
AIZIP_API void aizip_close(void* archive);

// 上一次打开是否因为「内核索要口令」而失败（区别于损坏/格式不支持）。
AIZIP_API int aizip_needs_password(void);

// ── 枚举 ──
AIZIP_API int aizip_entry_count(void* archive);

// 第 index 个条目的字段；下标越界返回 0。
// 字符串指针由库持有，直到 close。
AIZIP_API int aizip_entry_path(void* archive, int index, const wchar_t** outPath);
AIZIP_API int aizip_entry_is_dir(void* archive, int index);
AIZIP_API int aizip_entry_size(void* archive, int index, unsigned long long* outSize);
AIZIP_API int aizip_entry_pack_size(void* archive, int index,
                                    unsigned long long* outSize);
AIZIP_API int aizip_entry_encrypted(void* archive, int index);
// Unix 纪元毫秒；0 表示未知。
AIZIP_API int aizip_entry_mtime(void* archive, int index, long long* outMillis);
AIZIP_API int aizip_entry_crc(void* archive, int index, unsigned int* outCrc);
AIZIP_API int aizip_entry_has_crc(void* archive, int index);
AIZIP_API int aizip_entry_method(void* archive, int index,
                                 const wchar_t** outMethod);

// 真正打开它的 handler 的格式显示名（"ZIP" / "7Z" / ...）；没有可读名字
// 时返回 0，让界面宁可空着也不写错。
AIZIP_API int aizip_format_name(void* archive, const wchar_t** outName);

// 包内所有条目都在同一个顶层目录下时写出该目录名并返回 1。
AIZIP_API int aizip_single_top_dir(void* archive, const wchar_t** outDir);

// 该路径是否是可识别的压缩包（按扩展名，22 项表）。
AIZIP_API int aizip_is_archive_path(const wchar_t* path);

// ── 解压 ──
//
// 会话式：begin 建一次操作，之后每轮 step 推进一小段。这样脚本可以在两次
// step 之间刷新界面、检查取消，而不需要一个 C 回调跳回脚本。
//
// targetDir 是落地根目录；indices 为 null 且 count 为 0 表示全部条目。
AIZIP_API int aizip_extract_begin(void* archive, const wchar_t* targetDir,
                                  const int* indices, int count,
                                  const wchar_t* password, void** outSession);
// 推进一次。返回：1 未完成 / 0 完成 / -1 出错 / -2 被取消。
// outDone / outTotal 是累计字节；outCurrent 是当前成员名（null 表示没有）。
AIZIP_API int aizip_extract_step(void* session, unsigned long long* outDone,
                                 unsigned long long* outTotal,
                                 const wchar_t** outCurrent);
AIZIP_API void aizip_extract_cancel(void* session);
AIZIP_API void aizip_extract_end(void* session);
// 覆盖策略：0=直接覆盖（无询问回调时的默认） 1=全部覆盖 2=全部跳过。
AIZIP_API void aizip_extract_set_overwrite(void* session, int policy);
// 本会话因「已存在」而跳过的条目数。
AIZIP_API int aizip_extract_skipped(void* session);
// 本会话是否因「口令不对」而失败（界面据此最多重问三次）。
AIZIP_API int aizip_extract_wrong_password(void* session);

// ── 压缩 ──
//
// sources 是要压的路径；每个源在包内的名字取它自己的 basename，目录则整个
// 递归进去——与资源管理器里「压缩这个文件夹」得到的结构一致。
AIZIP_API int aizip_compress_begin(const wchar_t* const* sources, int count,
                                   const wchar_t* archivePath,
                                   const wchar_t* password, void** outSession);
// 与解压同形：1 未完 / 0 完成 / -1 出错 / -2 取消。
AIZIP_API int aizip_compress_step(void* session, unsigned long long* outDone,
                                  unsigned long long* outTotal,
                                  const wchar_t** outCurrent);
AIZIP_API void aizip_compress_cancel(void* session);
AIZIP_API void aizip_compress_end(void* session);

// 压缩参数（begin 之后、第一次 step 之前设）。
// level：0=存储 1=最快 3=快速 5=标准 7=最大 9=极限
AIZIP_API void aizip_compress_set_level(void* session, int level);
// solid：只有 7z 支持；其余格式忽略。
AIZIP_API void aizip_compress_set_solid(void* session, int solid);
// 格式按显示名给（"ZIP" / "7Z" / "TAR" / "GZ" / "TAR.GZ"）；空表示按输出
// 文件扩展名推断。
AIZIP_API void aizip_compress_set_format(void* session, const wchar_t* formatName);
// 分卷大小（字节，0 = 不分卷）；分卷输出为 name.001 / name.002 ...
AIZIP_API void aizip_compress_set_volume(void* session, unsigned long long bytes);

#ifdef __cplusplus
}
#endif
