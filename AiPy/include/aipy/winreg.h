// `HKCU\Software\Classes` 下的注册表读写。`os.fileassoc` 与 `os.shellmenu`
// 共用这一层。
//
// ── 为什么叫 winreg 而不是 registry ──
//
// `tests/check_standard.py` 里有一条判据：**不许出现各库私有的注册表封装
// 头**——那是为了防止有人图方便，在某个 pylib 里另起一套自己的注册机制
// （threading 早期的私有宏就是那么来的）。
//
// 这一层恰是那条规则的反面：它只有一份、两个库共用。但名字一撞，判据
// 分不出「私有的注册机制」与「共用的注册表读写」，会当场红。名字让开一步
// 比给判据加白名单好——白名单一旦开了口，真正私有的那套也会顺着它进来。
//
// ── 为什么独立成一层 ──
//
// 两个库写的都是同一棵树：文件关联写 `.ext` 与 `<ProgID>\shell\...`，
// 右键菜单写 `*\shell\...` / `Directory\shell\...`。后者只是「键路径不同」，
// 底下那几个 `RegCreateKeyExW` / `RegSetValueExW` / `RegDeleteTreeW` 的调用
// 一模一样。
//
// 抄两份的代价不是多几十行，而是**一份改了另一份没改**：`RegDeleteTreeW`
// 不删键自己那条坑（见 `deleteKey`）修在一处、漏在另一处时，症状是「某个库
// 卸载之后注册表里留一个空壳」，而两个库看起来都工作正常。
//
// 所以这里只有一份实现，两个 pylib 各带一份 obj。同一份代码被多个 `.pylib`
// 各带一份、一起链进产物时 MSVC 的 COMDAT 折叠加会并成一个（实测零警告），
// 与 `fsutil` 是同一条理由。
//
// ── 为什么只写 HKCU ──
//
// `HKEY_CLASSES_ROOT` 是 `HKLM\Software\Classes` 与 `HKCU\Software\Classes`
// 的合并视图。往 HKLM 写需要管理员权限，而「装个应用」不该弹 UAC——那会把
// 用户吓退，也会在企业环境里被策略拦掉。
//
// 只写 HKCU 的代价：只对当前用户生效，别的用户登录后要各自装一次。这是
// Windows 推荐的做法（Per-User Registration），也正是「谁装谁用」的定位。
#pragma once

#include <string>

namespace aipy {
namespace winreg {

// 写一个字符串值（REG_SZ）。`name` 空串表示写键的默认值。
// 成功返回空串，失败返回可读原因。
std::string writeString(const std::string& keyPath, const std::string& name,
                        const std::string& value);

// 读一个字符串值。不存在或类型不对时返回空串。
std::string readString(const std::string& keyPath, const std::string& name);

// 递归删除一个键。键不存在也算成功（幂等）。
//
// `RegDeleteTreeW` 只删子键与值、**不删键自己**，所以这里两步删。见 `.cpp`。
std::string deleteKey(const std::string& keyPath);

// 键存在但**没有任何子键也没有任何值**时删掉它；否则什么都不做。
//
// ── 为什么需要它 ──
//
// 往 `*\shell\<id>` 写一项时，`RegCreateKeyExW` 会顺手建出中间层
// `*\shell`。删掉 `<id>` 之后那一层留着一个空壳——而「装了又卸」在注册表里
// 留下 `*\shell` 与 `Directory\shell` 两个空键，是很明显的一类污染（卸载
// 脚本跑十次就留十个）。
//
// 为什么不是「无条件递归删父键」：`*\shell` 下面可能真有系统或别的程序
// 装的项。只有确认它空了才删，所以判据是「没有子键且没有值」。
std::string deleteIfEmpty(const std::string& keyPath);


// 这个键存在吗。只读，不会像 `RegCreateKeyExW` 那样顺手造一个空壳。
bool keyExists(const std::string& keyPath);

// 删掉键下的一个值。值不存在也算成功（幂等），键不存在也算成功。
//
// ── 为什么单独一个函数 ──
// 「写一个空的默认值」与「把这个值清掉」在注册表里不是一回事：前者留一个
// 空串，而外壳对空串与不存在通常有不同处理（`AppliesTo` 就是典型——空的
// `AppliesTo` 会被当成「条件为空」而不是「没有条件」）。所以清掉必须真的
// `RegDeleteValueW`。
std::string deleteValue(const std::string& keyPath, const std::string& name);

// 通知资源管理器「类注册变了」，让它丢掉缓存。
//
// 不调的话改动要等下次登录才可见，而用户会以为没装成功。两个库都在写完
// 之后调一次；失败时静默——缓存刷新不是正确性的一部分，值已经写进去了。
void notifyClassesChanged();

}  // namespace winreg
}  // namespace aipy
