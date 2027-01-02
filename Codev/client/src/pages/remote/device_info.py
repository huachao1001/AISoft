"""在线设备的显示信息与设备授权分开处理。"""

import os


PLATFORMS = {
    "windows": ["Windows", "device_windows.svg", "#1976E8"],
    "macos": ["macOS", "device_apple.svg", "#414B59"],
    "ios": ["iOS", "device_apple.svg", "#414B59"],
    "android": ["Android", "device_android.svg", "#138354"],
    "linux": ["Linux", "device_linux.svg", "#374658"],
    "chromeos": ["ChromeOS", "device_web.svg", "#1874BA"],
}


def platform_info(device):
    key = device.get("platform", "")
    if key in PLATFORMS:
        return PLATFORMS[key]
    if device.get("kind") == "client":
        return ["浏览器", "device_web.svg", "#546C8F"]
    return ["电脑", "nav_remote.svg", "#546C8F"]


def display_name(device):
    computer = device.get("computerName", "")
    alias = device.get("name", "")
    if computer and alias and alias != computer:
        return computer + " · " + alias
    return computer or alias or "未知设备"


def device_list(host):
    local = {"id": "local", "kind": "agent", "platform": "windows",
             "computerName": os.getenv("COMPUTERNAME", "") or "本机", "epoch": host.online}
    paired = []
    others = []
    for device in host.devices:
        if not host.online or not device.get("epoch"):
            continue
        if device["id"] == host.device:
            local["name"] = device["name"]
            local["computerName"] = device.get("computerName") or local["computerName"]
            local["platform"] = device.get("platform") or local["platform"]
        elif device["kind"] == "agent" and device.get("paired"):
            paired.append(device)
        else:
            others.append(device)
    return [local] + paired + others
