"""Package only release files. Never include local configuration or databases."""

from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
CLIENT = ROOT / "dist" / "remote"
DESKTOP_FILES = (
    "Codev.exe", "codev-gateway.exe", "LICENSE-frp.txt",
    "libcrypto-3-x64.dll", "libssl-3-x64.dll", "libgcc_s_seh-1.dll",
    "libstdc++-6.dll", "libwinpthread-1.dll",
)
DEPLOY_FILES = (
    "server/README.md", "server/CMakeLists.txt", "server/compose.yaml",
    "server/deploy/Caddyfile", "server/Dockerfile", "server/Dockerfile.dockerignore",
    "server/src/*.cpp", "server/src/*.h",
    "protocol/CMakeLists.txt", "protocol/*.cpp", "protocol/*.h",
    "protocol/frp/go.mod", "protocol/frp/go.sum", "protocol/frp/LICENSE-frp.txt",
    "protocol/frp/frps/*.go",
    "web/index.html", "web/manifest.json", "web/icon.svg",
    "web/*.css", "web/*.mjs",
)


def write_package(target, entries):
    target.parent.mkdir(parents=True, exist_ok=True)
    temporary = target.with_suffix(".zip.part")
    with ZipFile(temporary, "w", compression=ZIP_DEFLATED) as package:
        for file, name in entries.items():
            package.write(file, name)
    temporary.replace(target)
    print(target)


def main():
    desktop = {CLIENT / name: name for name in DESKTOP_FILES}
    desktop[ROOT / "server/README.md"] = "README.md"
    deploy = {}
    for pattern in DEPLOY_FILES:
        files = sorted(ROOT.glob(pattern))
        if not files:
            raise FileNotFoundError(pattern)
        for file in files:
            deploy[file] = file.relative_to(ROOT).as_posix()
    write_package(ROOT / "dist/Codev-Remote-win64.zip", desktop)
    write_package(ROOT / "server/dist/CodevServer-deploy.zip", deploy)


if __name__ == "__main__":
    main()
