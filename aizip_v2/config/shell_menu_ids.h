// 右键菜单组件的标识：COM 外壳、注册代码、宿主脚本三方共用。
//
// ── 为什么单独一个头 ──
// 三个地方必须拿到同一份值：COM 外壳比对 CLSID、注册代码写注册表、
// 组件自己去读 AppPath。写重复了就是「注册表里是 A、组件认的是 B」，
// 症状是右键菜单根本不出现，而注册表逐项看全都正确。
//
// ── 发布后不能再改 ──
// 已安装用户的 CLSID 与挂载键都由这些值推出。改了等于让他们的菜单失效，
// 而卸载时也找不到旧的那一份。
#pragma once

// 组件文件名（与 AiZip.exe 同目录）。
#define AIZIP_SHELL_MENU_COMPONENT L"AiZipConfig.dll"

// 宿主程序文件名。组件按它兜底定位 exe（正常情况下走 CLSID\AppPath）。
#define AIZIP_SHELL_MENU_EXE_NAME L"AiZip.exe"

// 组件类标识。用 GUID 而不是名字：COM 只认 GUID。
#define AIZIP_SHELL_MENU_CLSID L"{7B1F2C3A-5D4E-4F60-9A8B-1C2D3E4F5A6B}"

// 挂载键的前缀。带应用前缀，避免与别的程序装的处理器重名。
#define AIZIP_SHELL_MENU_HANDLER_ID L"AIZip"
