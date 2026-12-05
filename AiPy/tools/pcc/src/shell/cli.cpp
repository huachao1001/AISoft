// CLI 的实现。
#include "pcc/shell/cli.h"

#include "pcc/backend/bundle.h"
#include "pcc/backend/fsutil.h"
#include "pcc/backend/link.h"
#include "pcc/backend/pack.h"
#include "pcc/backend/peimage.h"
#include "pcc/backend/pylib.h"
#include "pcc/backend/resources.h"
#include "pcc/codegen/codegen.h"
#include "pcc/diagnostics.h"
#include "pcc/frontend/lexer.h"
#include "pcc/frontend/parser.h"
#include "pcc/shell/disasm.h"

// 布局编译器。pcc 静态链同一份代码，而不是去 spawn 一个兄弟 exe——
// 理由见 CMakeLists.txt 里「布局编译器」那一段。
#include "layoutc/compiler.h"

#include "aipy/bytecode.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace pcc {
namespace {

// 模块名默认取文件名（不带扩展名），与 compile_file 一致。
std::string moduleNameOf(const std::string& path) {
  return baseName(stripExtension(path));
}

// ── 本地模块解析 ──
//
// `import shop.model` 在 `main.py` 里指的是 `main.py` 旁边的
// `shop/model.py`——**点分名就是路径**，与 Python 一样（只是不收包目录：
// AiPy 的模块没有包级初始化概念，一个文件就是一个模块）。
//
// ── 为什么必须在编译期解析 ──
//
// 产物是一个 exe + 一份字节码，拿到它的人机器上既没有解释器也没有源码树。
// 「运行期按 import 再去磁盘找模块」在交付形态下根本不可能成立。所以这
// 一步是编译期的事：解析、读源码、按依赖顺序编进同一份字节码。
//
// ── 环 ──
//
// 报错而不是尽力而为。Python 里循环 import 能「碰巧工作」是因为它在执行
// 到 import 那一刻才去找模块，部分初始化的模块对象是可见的；AiPy 是静态
// 拼接，没有半初始化状态可言，支持它就得引入一个真正别扭的模型。
std::string modulePathOf(const std::string& baseDir, const std::string& module) {
  const std::string separator = pathSeparator();
  std::string relative;
  for (const char ch : module) {
    if (ch == '.') {
      relative += separator;
    } else {
      relative.push_back(ch);
    }
  }
  return joinPath(baseDir, relative + ".py");
}

struct ModuleSource {
  std::string name;
  std::string path;
  NodePtr tree;
  std::vector<std::string> exports;
  std::vector<std::string> classes;
};

// 收集一个模块的顶层导出名：def / class / 模块级赋值。
//
// 这份清单只用于两件事：`from m import X` 的校验，和 `import *` 的展开。
// 它**不**决定编译：真正的编译仍然走完整的 AST。
void collectExports(const Node& module, std::vector<std::string>* out,
                    std::vector<std::string>* classes) {
  auto add = [out](const std::string& name) {
    if (name.empty()) return;
    for (const std::string& existing : *out) {
      if (existing == name) return;
    }
    out->push_back(name);
  };
  for (const auto& child : module.children) {
    if (child->kind == Kind::FunctionDef ||
        child->kind == Kind::AsyncFunctionDef) {
      add(child->text);
      continue;
    }
    if (child->kind == Kind::ClassDef) {
      add(child->text);
      // 类要单独记：调用点上 INSTANTIATE 与 CALL 是两条编法。
      if (classes != nullptr) classes->push_back(child->text);
      continue;
    }
    // 模块级赋值也算导出：`PI = 3` 之后 `from m import PI` 是合法的。
    if (child->kind == Kind::Assign || child->kind == Kind::AnnAssign) {
      if (!child->children.empty() && child->children[0]->kind == Kind::Name) {
        add(child->children[0]->text);
      }
    }
  }
}

bool parseFileTree(const std::string& path, NodePtr* out, std::string* error) {
  std::string source;
  if (!readFileText(path, &source)) {
    *error = diag::fileNotFound(path);
    return false;
  }
  if (source.size() >= 3 && static_cast<unsigned char>(source[0]) == 0xEF &&
      static_cast<unsigned char>(source[1]) == 0xBB &&
      static_cast<unsigned char>(source[2]) == 0xBF) {
    source = source.substr(3);
  }
  Lexer lexer(source, path);
  if (!lexer.tokenize()) {
    const LexError& failure = lexer.error();
    *error = path + ":" + std::to_string(failure.line) + ":" +
             std::to_string(failure.col + 1) + ": error: " + failure.message;
    return false;
  }
  Parser parser(lexer.tokens(), path);
  NodePtr module = parser.parseModule();
  if (!module) {
    const ParseError& failure = parser.error();
    *error = path + ":" + std::to_string(failure.line) + ":" +
             std::to_string(failure.col + 1) + ": error: " + failure.message;
    return false;
  }
  *out = std::move(module);
  return true;
}

// 被 `import` 提到的、且能在磁盘上找到的模块名。
//
// 判据是「文件存在」而不是「它长得像模块名」：`import os` / `import json`
// 这些是 pylib，磁盘上没有 os.py，自然不会被当成本地模块。这条规则让
// 「本地模块」与「系统库」共存而不需要白名单——放一个 os.py 到脚本旁边
// 就覆盖系统的 os，与 Python 的行为一致，也与 pylib 的查找顺序一致。
void collectLocalModuleNames(const Node& module, const std::string& baseDir,
                             std::vector<std::string>* found) {
  auto add = [found](const std::string& name) {
    if (name.empty()) return;
    for (const std::string& existing : *found) {
      if (existing == name) return;
    }
    found->push_back(name);
  };

  std::deque<const Node*> queue;
  queue.push_back(&module);
  while (!queue.empty()) {
    const Node* current = queue.front();
    queue.pop_front();
    if (current->kind == Kind::Import) {
      for (const auto& alias : current->children) {
        if (fileExists(modulePathOf(baseDir, alias->text))) add(alias->text);
      }
    } else if (current->kind == Kind::ImportFrom && !current->text.empty()) {
      if (fileExists(modulePathOf(baseDir, current->text))) add(current->text);
    }
    for (const auto& child : current->children) {
      if (child) queue.push_back(child.get());
    }
  }
}

// 按依赖顺序收集所有本地模块（依赖在前）。
// `visiting` 是当前 DFS 路径，用来报环；`ordered` 是已收进结果的。
//
// 出错时把说明写进 `importError` 而不是立刻打印：这一层不知道调用方是
// `pcc app.py out.bc` 还是 `pcc --exe`，打印的格式由那一层决定。
bool collectLocalModules(const Node& module, const std::string& baseDir,
                         std::vector<std::string>* visiting,
                         std::vector<ModuleSource>* ordered,
                         std::string* importError) {
  std::vector<std::string> direct;
  collectLocalModuleNames(module, baseDir, &direct);
  for (const std::string& name : direct) {
    bool already = false;
    for (const ModuleSource& existing : *ordered) {
      if (existing.name == name) already = true;
    }
    if (already) continue;

    for (std::size_t i = 0; i < visiting->size(); ++i) {
      if ((*visiting)[i] != name) continue;
      // 只留环上那一段，把 DFS 进入环之前的部分切掉。
      std::vector<std::string> chain(
          visiting->begin() + static_cast<std::ptrdiff_t>(i), visiting->end());
      chain.push_back(name);
      *importError = diag::importCycle(chain);
      return false;
    }

    ModuleSource entry;
    entry.name = name;
    entry.path = modulePathOf(baseDir, name);
    if (!parseFileTree(entry.path, &entry.tree, importError)) {
      // 上一句已经确认文件存在；这里失败是语法错误，报错带模块文件的
      // 真实路径与行号。
      return false;
    }
    collectExports(*entry.tree, &entry.exports, &entry.classes);

    visiting->push_back(name);
    if (!collectLocalModules(*entry.tree, baseDir, visiting, ordered,
                             importError)) {
      return false;
    }
    visiting->pop_back();

    ordered->push_back(std::move(entry));
  }
  return true;
}


bool compileFile(const std::string& path, Program* program,
                 std::string* error) {
  NodePtr module;
  if (!parseFileTree(path, &module, error)) return false;

  // ── 本地模块：先收集、按依赖顺序编进同一份字节码 ──
  //
  // 只有在源码树里确实存在同名 .py 时才算本地模块（见 collectLocalModuleNames），
  // 所以 `import os` 这类 pylib 导入完全不受影响。没有本地模块时这条路径
  // 一条指令都不多做——单文件脚本的产物与加这个功能之前逐字节相同。
  const std::string baseDir = path.empty() ? std::string() : dirName(path);
  std::vector<ModuleSource> localModules;
  {
    std::vector<std::string> visiting;
    std::string importError;
    if (!collectLocalModules(*module, baseDir, &visiting, &localModules,
                             &importError)) {
      *error = importError;
      return false;
    }
  }

  CodeGen codegen(path, moduleNameOf(path));
  // 先声明**全部**本地模块再编译：一个模块可以 import 另一个模块，
  // 声明表要一次给全，否则先编的模块看不到后编的模块的导出名。
  for (const ModuleSource& entry : localModules) {
    ModuleDecl declaration;
    declaration.name = entry.name;
    declaration.exports = entry.exports;
    declaration.classes = entry.classes;
    codegen.declareModule(declaration);
  }

  // 依赖在前、主模块在最后：与「先执行 import 的模块、再执行本模块」等价。
  for (const ModuleSource& entry : localModules) {
    codegen.setModulePrefix(entry.name + ".");
    if (!codegen.compileImportedModule(*entry.tree, entry.name)) {
      const CompileError& failure = codegen.error();
      *error = entry.path + ":" + std::to_string(failure.line) + ":" +
               std::to_string(failure.col) + ": error: " + failure.message;
      return false;
    }
  }
  codegen.setModulePrefix(std::string());
  if (!codegen.compile(*module)) {
    const CompileError& failure = codegen.error();
    *error = path + ":" + std::to_string(failure.line) + ":" +
             std::to_string(failure.col) + ": error: " + failure.message;
    return false;
  }
  *program = codegen.program();
  return true;
}

// 从扩展表里取出模块名，去重、保持首次出现顺序。
//
// 按需链接的判据是**扩展表**（真的调用了）而不是 import 表（只是提到）：
// `import text` 但一个 text 函数都没用，不该把 text 的库链进去。
//
// 不带点号的名字是**裸名**（`open`），不是模块名：它由 relink 扫 --lib-dir
// 解析成「哪个库声明了它」。这里跳过，否则会去找一个叫 open.pylib 的库。
std::vector<std::string> extensionModules(const Program& program) {
  std::vector<std::string> modules;
  for (const std::string& qualified : program.extensions) {
    const std::size_t dot = qualified.find('.');
    if (dot == std::string::npos) continue;  // 裸名：交给 relink 解析
    const std::string module = qualified.substr(0, dot);
    if (module.empty()) continue;
    bool found = false;
    for (const std::string& existing : modules) {
      if (existing == module) found = true;
    }
    if (!found) modules.push_back(module);
  }
  return modules;
}

// ── 资源：脚本旁边的 `assets/` 目录 ──
//
// 约定是「资源跟着脚本走」：`app.py` 旁边的 `assets/main.xml` 就是资源名
// `main`。判据不是配置清单，而是目录本身——这与 `examples/` 的约定同一
// 形状：**位置就是身份**。
//
// 为什么不需要新命令行选项：`pcc --exe app.py app.exe` 已经把「脚本在
// 哪」说清楚了，资源相对它定位是唯一没有歧义的答案。多一个 `--resource`
// 就等于允许「脚本在这、资源在那」，而那种分裂没有任何用处，只会在构建
// 脚本里多一份要维护的清单。
//
// 名字是**文件名去掉扩展名**（与 AiUI/PyUI 的布局名一致），递归子目录时
// 用 `/` 连接（`pages/main`）。扩展名不进名字，所以 `main.xml` 就是
// `main`——脚本里写 `ui.load("main")`。
//
// ── XML 在这里编译，不进产物 ──
//
// `.xml` 一律当场编成二进制布局再嵌。理由见 `layout/format.h` 与
// `tools/layoutc`：XML 里的别名、数字与布尔、简写展开全是编译期的决定，
// 而留到运行期就得在库里带一个解析器＋两张别名表＋一套类型猜测，且那些
// 猜错的症状是「打包成功、界面出来、只少一块」。
//
// **不做「XML 原样放进去、运行期再解析」的回退。** 那条路让运行期必须
// 永久保留 XML 概念，而两条路径并存时「哪条在生效」取决于资源内容——
// 那是最难查的一类差异（同一个包在旧版本看着对、新版本错了）。
//
// 其余扩展名（`.svg` / `.png`）原样搬：它们是数据，不是布局。
std::vector<std::pair<std::string, std::string>> collectResources(
    const std::string& script, std::string* error) {
  std::vector<std::pair<std::string, std::string>> resources;
  const std::string root = joinPath(dirName(absolutePath(script)), "assets");
  if (!directoryExists(root)) return resources;

  // 显式栈代替递归：目录层级不深，但递归 + 异常的组合在打包器里没有收益。
  std::vector<std::string> pending;
  pending.push_back(root);
  while (!pending.empty()) {
    const std::string directory = pending.back();
    pending.pop_back();
    for (const std::string& entry : listDirectory(directory)) {
      const std::string path = joinPath(directory, entry);
      if (directoryExists(path)) {
        pending.push_back(path);
        continue;
      }
      const std::string stem = stripExtension(entry);
      if (stem.empty()) continue;
      // 相对 assets/ 的路径，分隔符统一成 `/`：名字是脚本里写的字符串，
      // 不该随打包机器的路径分隔符变化。
      std::string name = path.substr(root.size());
      while (!name.empty() && (name[0] == '\\' || name[0] == '/')) {
        name.erase(name.begin());
      }
      name = stripExtension(name);
      for (char& ch : name) {
        if (ch == '\\') ch = '/';
      }

      std::vector<std::uint8_t> bytes;
      if (!readFileBytes(path, &bytes)) {
        *error = "cannot read resource " + path;
        return {};
      }

      // 布局：编译成二进制。扩展名判断用原始文件名（`stripExtension` 之
      // 后名字已经不带扩展名了）。
      if (extensionOf(entry) == ".xml") {
        const std::string source(reinterpret_cast<const char*>(bytes.data()),
                                 bytes.size());
        std::vector<std::uint8_t> compiled;
        // origin 用相对 assets/ 的路径：报错时作者要照着它去改文件，而
        // 打包机上的绝对路径在别的机器上没有意义。
        if (!layoutc::compileLayout(source, "assets/" + name, &compiled,
                                    error)) {
          return {};
        }
        bytes = std::move(compiled);
      }

      resources.emplace_back(
          name, std::string(reinterpret_cast<const char*>(bytes.data()),
                            bytes.size()));
    }
  }
  // 顺序稳定：目录枚举顺序不保证，而产物内容应当可复现（同一份源码打两次
  // 应当得到逐字节相同的 exe，否则任何「产物比对」都不可用）。
  std::sort(resources.begin(), resources.end());
  return resources;
}

// 本次产物里有没有链进这几个函数中的任意一个。
//
// `linkResult.functions` 是 `模块.函数` 的形状（见 link.cpp 的
// `result->functions.push_back(group.module + "." + function)`），所以这里
// 拼出来逐个比即可，不需要再维护一张额外的集合。
bool anyFunctionLinked(const LinkResult& linkResult,
                       const std::string& module,
                       const std::vector<std::string>& functions) {
  for (const std::string& function : functions) {
    const std::string qualified = module + "." + function;
    for (const std::string& linked : linkResult.functions) {
      if (linked == qualified) return true;
    }
  }
  return false;
}

// 把本次真正需要的载荷文件解到输出目录。
//
// ── 为什么要看函数，而不只看模块 ──
//
// 一个模块里可能混着两种能力。`os.shellmenu` 的静态动词（`add`/`remove`）
// 只写注册表，一行 dll 都不需要；动态菜单（`register_component`）必须带那个
// 进程内 COM 组件。只按模块名筛，用静态动词的程序也会平白多一个 165 KB 的
// dll——而那正是「一刀切全部打包」。
//
// 所以载荷可以声明 `triggerFunctions`：只有本次链进来的函数里有其中之一时
// 才解它。没有声明就退回「模块被链接即带」，与改动之前一致。
//
// ── 为什么在这里而不是 `link` 里 ──
//
// 载荷文件不参与链接，它们的归宿是「exe 旁边」——那要等输出路径确定之后
// 才知道。`relink` 只负责回答「哪些模块、哪些函数被链进来了」，落盘这一步
// 跟着产物走。
//
// ── 失败只警告不中断 ──
//
// exe 本身已经可用（载荷只影响右键菜单这类可选功能）。为了一个拷贝失败
// 丢掉整个打包结果，比少一个 dll 更难解释。
void extractPayloads(const LinkResult& linkResult, const std::string& outDir,
                     std::string* error) {
  // 「模块.函数」→ 便于按模块查。`linkResult.functions` 就是这种形状。
  std::vector<std::string> written;
  for (const auto& entry : linkResult.moduleArchives) {
    Pylib pylib;
    std::string local;
    if (!pylib.open(entry.second, &local)) {
      if (error != nullptr) *error = local;
      continue;
    }
    for (const PylibPayload& payload : pylib.payloadForModule(entry.first)) {
      // 声明了触发函数就要求至少一个真的被链接进来。
      if (!payload.triggerFunctions.empty() &&
          !anyFunctionLinked(linkResult, payload.module,
                             payload.triggerFunctions)) {
        continue;
      }
      std::vector<std::uint8_t> bytes;
      if (!pylib.readPayload(payload.path, &bytes, &local)) {
        if (error != nullptr) *error = local;
        continue;
      }
      const std::string name = baseName(payload.path);
      // 多个归档提供同名载荷时只写一次（同一个 dll 被两个归档各带一份）。
      bool duplicated = false;
      for (const std::string& existing : written) {
        if (existing == name) duplicated = true;
      }
      if (duplicated) continue;
      if (writeFileBytes(joinPath(outDir, name), bytes)) {
        written.push_back(name);
      } else if (error != nullptr) {
        *error = "cannot write " + joinPath(outDir, name);
      }
    }
  }
}

int bundleMain(const std::string& source, const std::string& output,
               const std::string& buildDir, std::string libraryDir,
               const std::string& iconPath, const std::string& version,
               const std::string& description) {
  if (!fileExists(source)) {
    std::fprintf(stderr, "cannot find %s\n", source.c_str());
    return 2;
  }
  if (output.empty()) {
    std::fprintf(stderr, "usage: pcc --exe <script.py> <app.exe>\n");
    return 2;
  }

  Program program;
  std::string error;
  if (!compileFile(source, &program, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  const std::vector<std::string> modules = extensionModules(program);

  // 中间字节码放临时目录：它是派生物，不该在源码树里留下 .bc。
  const std::string scratch =
      joinPath(tempDirectory(), "pcc_" + std::to_string(::GetCurrentProcessId()));
  // 创建目录：先试，已存在就用（临时目录同名冲突出错也无所谓，后面会覆盖）。
  ::CreateDirectoryA(scratch.c_str(), nullptr);

  const std::string bytecode = joinPath(scratch, "app.bc");
  if (!writeBytecode(program, bytecode, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  // ── 一律重链接，没有「复制现成 launcher」那条旁路 ──
  //
  // 曾经分两条路：纯脚本直接复制 aipy_app.exe（不用链接器），用到扩展才
  // 重链接。取消它的理由是**第三方库必然要链接**——交付目录里既然一定有
  // 一份能链的语言运行时（core.pylib），就不该再维护第二个基座。
  //
  // 代价：打包一定有 link.exe 的开销（约 1 秒），且机器上必须有链接器。
  // 收益：`dist/` 里只有一个编译器加一个归档目录，没有第二份「同一份入口
  // 代码的另一种形态」，也就没有「哪份在生效」这个问题。
  //
  // 判据不是「脚本有没有用到扩展」而是「有没有地方可链」：零扩展的脚本
  // 同样走这里，只是不点名任何 pylib 符号。
  //
  // dist 里带 lib/core.pylib，拿到它的目录就能重链接，不需要 --build-dir；
  // 否则必须给构建目录（要从里面拿运行时库）。
  //
  // lib-dir 一律转成绝对路径：配方里的 obj 与库都是相对它的，而 link.exe
  // 的工作目录是我们给的临时目录，相对路径在那边会指错地方。
  if (!libraryDir.empty()) libraryDir = absolutePath(libraryDir);
  const bool distMode =
      !libraryDir.empty() &&
      fileExists(joinPath(joinPath(libraryDir, "lib"), "core.pylib"));
  if (buildDir.empty() && !distMode) {
    std::fprintf(stderr,
                 "cannot relink: pass --lib-dir (a directory containing "
                 "lib/core.pylib) or --build-dir\n");
    return 2;
  }
  if (libraryDir.empty()) libraryDir = dirName(buildDir);

  const std::string relinked = joinPath(scratch, "launcher.exe");
  // 产物形态由脚本本身决定：有 `class X(Activity)` 就是图形界面程序。
  //
  // 不给用户加开关的理由：`Activity` 是语言里唯一的类形态，也就是「这个
  // 脚本有界面」的确切信号。多加一个 `--console` / `--gui` 选项等于让同一件
  // 事有两个真相源，而写错的表现是「双击后看不到任何输出」——用户不会知道
  // 该去改哪个开关。
  const Subsystem subsystem =
      program.hasActivity ? Subsystem::Gui : Subsystem::Console;

  // ── 图标与版本信息写成 `.res` ──
  //
  // 必须在这里（`relink` 之前）：它是链接器的输入。`iconPath` / `version`
  // 都由调用方从 `assets/` 里挑——pcc 不替脚本猜哪个文件是图标。
  std::string resourceFile;
  if (!iconPath.empty() || !version.empty()) {
    resourceFile = joinPath(scratch, "app.res");
    // 描述默认取 exe 文件名：属性对话框里那一行「文件说明」空着比写错好，
    // 而 exe 名是作者已经决定的那个标识。
    const std::string label =
        description.empty() ? baseName(stripExtension(output)) : description;
    if (!writeResourceScript(resourceFile, iconPath, version, label, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
  }

  LinkResult linkResult;
  if (!relink(buildDir, libraryDir, modules, relinked, program.extensions,
              &linkResult, &error, scratch, subsystem, resourceFile)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  std::uint64_t size = 0;
  std::vector<std::pair<std::string, std::string>> resources =
      collectResources(source, &error);
  if (!error.empty()) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  if (!bundleExecutable(relinked, bytecode, output, &size, &error, resources)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  // ── 载荷文件：解到产物 exe 旁边 ──
  //
  // 只解本次真的链进来的模块名下的那些（`os.shellmenu` 的右键菜单组件是
  // 唯一一个）。顺序放在 bundle 之后：那一刻输出目录一定存在，且失败时
  // 只留一句警告——exe 本身已经能跑。
  extractPayloads(linkResult, dirName(absolutePath(output)), &error);
  if (!error.empty()) {
    std::fprintf(stderr, "warning: %s\n", error.c_str());
    error.clear();
  }
  const std::uint64_t payload = fileSize(bytecode);

  std::printf("%s -> %s (%llu bytes = launcher %llu KB + script %llu bytes)\n",
              source.c_str(), output.c_str(),
              static_cast<unsigned long long>(size),
              static_cast<unsigned long long>((size - payload) / 1024),
              static_cast<unsigned long long>(payload));
  if (!resources.empty()) {
    // 资源也报出来：打包成功但资源没进去时，症状是「运行时说找不到 main」，
    // 而这一行能立刻区分「没收集到」与「收集到了但名字不对」。
    std::printf("  resources: ");
    for (std::size_t i = 0; i < resources.size(); ++i) {
      std::printf("%s%s (%llu bytes)", i == 0 ? "" : ", ",
                  resources[i].first.c_str(),
                  static_cast<unsigned long long>(resources[i].second.size()));
    }
    std::printf("\n");
  }
  if (!linkResult.functions.empty()) {
    std::printf("  linked functions: ");
    for (std::size_t i = 0; i < linkResult.functions.size(); ++i) {
      std::printf("%s%s", i == 0 ? "" : ", ",
                  linkResult.functions[i].c_str());
    }
    std::printf("\n");
  }
  return 0;
}

// 取出 --flag value 形式的选项。找到就返回 true 并删掉这两项。
bool takeOption(std::vector<std::string>* args, const std::string& flag,
                std::string* value, bool* missing) {
  for (std::size_t i = 0; i < args->size(); ++i) {
    if ((*args)[i] != flag) continue;
    if (i + 1 >= args->size()) {
      *missing = true;
      return false;
    }
    *value = (*args)[i + 1];
    args->erase(args->begin() + static_cast<long>(i),
                args->begin() + static_cast<long>(i) + 2);
    return true;
  }
  return false;
}

// 打出每份资源的前 n 个字节（可打印字符原样，其余打成点）。
//
// 这条输出的唯一用途是「看产物里到底是哪种格式」：编译后的布局以
// `AIPYLAY1` 开头，XML 原文以 `<` 开头。资源清单本身对两者都通过，所以
// 需要一个直接看内容的手段——而把它做成断言友好的单行，比让测试去解析
// 整个 exe 便宜得多。
//
// `--dump <name>` 换成完整内容，用 base64 打出来。为什么要 base64 而不是
// 原样写：产物是二进制，stdout 走文本管道时会按控制台的代码页转一遍，
// 那会静默改掉字节。base64 是「原样搬运」的唯一稳妥形状。
bool printResourceHeads(const std::string& path,
                        const std::vector<std::pair<std::string, std::uint32_t>>&
                            resources,
                        std::uint32_t headBytes, const std::string& dumpName) {
  for (const auto& entry : resources) {
    if (!dumpName.empty() && entry.first != dumpName) continue;
    std::vector<std::uint8_t> body;
    if (!readResourceContent(path, entry.first, &body)) {
      std::printf("%s (missing)\n", entry.first.c_str());
      continue;
    }
    if (!dumpName.empty()) {
      std::printf("%s %u\n", entry.first.c_str(),
                  static_cast<unsigned>(body.size()));
      static const char kDigits[] =
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
      for (std::size_t at = 0; at < body.size(); at += 3) {
        const std::uint32_t a = body[at];
        const std::uint32_t b = at + 1 < body.size() ? body[at + 1] : 0;
        const std::uint32_t c = at + 2 < body.size() ? body[at + 2] : 0;
        const std::uint32_t triple = (a << 16) | (b << 8) | c;
        std::putchar(kDigits[(triple >> 18) & 0x3F]);
        std::putchar(kDigits[(triple >> 12) & 0x3F]);
        std::putchar(at + 1 < body.size() ? kDigits[(triple >> 6) & 0x3F] : '=');
        std::putchar(at + 2 < body.size() ? kDigits[triple & 0x3F] : '=');
      }
      std::putchar('\n');
      continue;
    }
    std::printf("%s ", entry.first.c_str());
    const std::uint32_t count = std::min<std::uint32_t>(
        headBytes, static_cast<std::uint32_t>(body.size()));
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto ch = static_cast<unsigned char>(body[i]);
      std::printf("%c", (ch >= 0x20 && ch < 0x7F) ? static_cast<char>(ch) : '.');
    }
    std::printf("\n");
  }
  return true;
}

}  // namespace

int runCommandLine(const std::vector<std::string>& args) {
  if (args.empty()) {
    std::fprintf(stderr,
                 "usage:\n"
                 "  pcc <script.py> [out.bc]\n"
                 "  pcc --disasm <file.bc>\n"
                 "  pcc --info <file.bc>\n"
                 "  pcc --exe <script.py> <app.exe> [--build-dir <dir>] "
                 "[--lib-dir <dir>]\n"
                 "  pcc --bundle <launcher.exe> <file.bc> <out.exe>\n"
                 "  pcc --unbundle <app.exe> <out.bc>\n"
                 "  pcc --linked-info <app.exe>\n"
                 "  pcc --resources <app.exe>\n"
                 "  pcc --layout <layout.xml> <out.bin>\n"
                 "  pcc --pylib-info <module.pylib>\n"
                 "\n"
                 "布局编译：`pcc --exe` 会把脚本旁边 assets/*.xml 编成二进制"
                 "布局后嵌入；\n"
                 "`pcc --layout` 单独编一份，便于检查；也可用 layoutc.exe。\n");
    return 2;
  }

  // 单独编译一份布局。
  //
  // 为什么 pcc 也要有这条：`--exe` 里的编译是隐式的——作者改完 XML 想知道
  // 「错在第几行」，最直接的办法是只编这一个文件，而不是打整个包再看报错。
  // 两条入口共用同一份编译器代码（`layoutc::compileLayout`），所以它们的
  // 报错一字不差。
  if (args[0] == "--layout") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: pcc --layout <layout.xml> <out.bin>\n");
      return 2;
    }
    std::string source;
    if (!readFileText(args[1], &source)) {
      std::fprintf(stderr, "cannot read %s\n", args[1].c_str());
      return 2;
    }
    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!layoutc::compileLayout(source, args[1], &bytes, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    if (!writeFileBytes(args[2], bytes)) {
      std::fprintf(stderr, "cannot write %s\n", args[2].c_str());
      return 2;
    }
    std::printf("%s -> %s (%u bytes)\n", args[1].c_str(), args[2].c_str(),
                static_cast<unsigned>(bytes.size()));
    return 0;
  }

  if (args[0] == "--info") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: pcc --info <file.bc>\n");
      return 2;
    }
    LoadedProgram program;
    std::string error;
    if (!loadBytecodeFile(args[1], &program, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    printInfo(program);
    return 0;
  }

  if (args[0] == "--resources") {
    // 列出打包产物里的资源名。存在的理由与 `--linked-info` 相同：
    // 「打包器说它收了」不是证据，「产物里真的有什么」才是。
    //
    // `--head <n>` 额外打出每份资源的前 n 个字节（按可打印字符，不可打印的
    // 打成点）。为什么需要：判断「产物里是编译后的布局还是 XML 原文」只能看
    // 头几个字节，而「资源在不在」这条判据对两种形态都成立——它正好盖不住
    // 这次要守的那件事。
    std::uint32_t headBytes = 0;
    std::vector<std::string> rest(args.begin(), args.end());
    bool missing = false;
    std::string headText;
    if (takeOption(&rest, "--head", &headText, &missing)) {
      headBytes = static_cast<std::uint32_t>(std::strtoul(headText.c_str(),
                                                          nullptr, 10));
    }
    std::string dumpName;
    if (takeOption(&rest, "--dump", &dumpName, &missing)) {
      // 完整内容用 base64 打（见 printResourceHeads 的理由）。
    }
    if (rest.size() < 2) {
      std::fprintf(stderr,
                   "usage: pcc --resources <app.exe> [--head <n>] "
                   "[--dump <name>]\n");
      return 2;
    }
    std::vector<std::pair<std::string, std::uint32_t>> resources;
    if (!readResources(rest[1], &resources)) {
      std::fprintf(stderr, "cannot read %s\n", rest[1].c_str());
      return 1;
    }
    if (resources.empty()) {
      // 空输出会让调用方以为「解析成功但结果为空」。宁可什么都不打，
      // 让 `--resources` 在没资源时是一行提示。
      std::printf("(no resources)\n");
      return 0;
    }
    if (headBytes > 0 || !dumpName.empty()) {
      return printResourceHeads(rest[1], resources, headBytes, dumpName) ? 0
                                                                        : 1;
    }
    for (const auto& entry : resources) {
      std::printf("%s %u\n", entry.first.c_str(), entry.second);
    }
    return 0;
  }

  if (args[0] == "--pylib-info") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: pcc --pylib-info <module.pylib>\n");
      return 2;
    }
    Pylib pylib;
    std::string error;
    if (!pylib.open(args[1], &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    const PylibManifest& manifest = pylib.manifest();
    std::printf("module: %s\n", manifest.module.c_str());
    std::printf("formatVersion: %d\n", manifest.formatVersion);
    // 多文件包（core.pylib）走 platform_files，platforms 表是空的——
    // 显示成「(none)」会让人以为这个包不支持任何平台。
    const auto files = pylib.filesForHost();
    if (!manifest.platformFiles.empty()) {
      std::printf("platforms: %d (multi-file)\n",
                  static_cast<int>(manifest.platformFiles.size()));
      for (const auto& platform : manifest.platformFiles) {
        std::printf("  %s%s\n", platform.first.c_str(),
                    platform.first == hostPlatformKey() ? "  (host)" : "");
        for (const auto& file : platform.second) {
          std::printf("    %-10s %s\n", file.first.c_str(),
                      file.second.c_str());
        }
      }
      std::printf("host files: %d\n", static_cast<int>(files.size()));
    } else if (manifest.platforms.empty()) {
      std::printf("platforms: (none; nativeLibrary=%s)\n",
                  manifest.nativeLibrary.c_str());
    } else {
      std::printf("platforms: %d\n",
                  static_cast<int>(manifest.platforms.size()));
      for (const auto& entry : manifest.platforms) {
        std::printf("  %-12s %s%s\n", entry.first.c_str(), entry.second.c_str(),
                    entry.first == hostPlatformKey() ? "  (host)" : "");
      }
      const std::string host = pylib.libraryForHost();
      std::printf("host library: %s\n",
                  host.empty() ? "(none available for this platform)"
                               : host.c_str());
    }
    std::printf("bytecode: %s\n",
                manifest.bytecode.empty() ? "(none)" : manifest.bytecode.c_str());
    // ── 模块表 ──
    //
    // 合并包（`system.pylib`）提供哪些模块，只能从这里看见。没有这一段，
    // 「包里有没有 os.path」就只剩「打包试试」一条路——而失败信息说的是
    // 「找不到模块」，不说是包的内容不对。
    if (!manifest.modules.empty()) {
      std::printf("modules: %d\n",
                  static_cast<int>(manifest.modules.size()));
      for (const PylibModule& entry : manifest.modules) {
        std::printf("  %-14s %d functions", entry.module.c_str(),
                    static_cast<int>(entry.functions.size()));
        if (!entry.bareNames.empty()) {
          std::printf(", bare: ");
          for (std::size_t i = 0; i < entry.bareNames.size(); ++i) {
            std::printf("%s%s", i == 0 ? "" : ", ",
                        entry.bareNames[i].c_str());
          }
        }
        if (!entry.subsystem.empty()) {
          std::printf(", subsystem: %s", entry.subsystem.c_str());
        }
        std::printf("\n");
        for (const std::string& function : entry.functions) {
          std::printf("    %s\n", function.c_str());
        }
      }
      return 0;
    }
    std::printf("functions: %d\n", static_cast<int>(manifest.functions.size()));
    for (const std::string& function : manifest.functions) {
      std::printf("  %s\n", function.c_str());
    }
    if (!manifest.bareNames.empty()) {
      std::printf("bare names: %d\n",
                  static_cast<int>(manifest.bareNames.size()));
      for (const std::string& name : manifest.bareNames) {
        std::printf("  %s\n", name.c_str());
      }
    }
    return 0;
  }

  if (args[0] == "--linked-info") {
    // 读产物 exe 里实际被链接进来的扩展。给测试用：摘要只是打包器
    // 自己说要点名什么，这里读的是链接器合并出来的结果。
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: pcc --linked-info <app.exe>\n");
      return 2;
    }
    LinkedExtensions linked;
    std::string error;
    if (!readLinkedExtensions(args[1], &linked, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    std::printf("\"modules\": [");
    for (std::size_t i = 0; i < linked.modules.size(); ++i) {
      std::printf("%s\"%s\"", i == 0 ? "" : ", ", linked.modules[i].c_str());
    }
    std::printf("],\n\"functions\": [");
    for (std::size_t i = 0; i < linked.functions.size(); ++i) {
      std::printf("%s[\"%s\", \"%s\"]", i == 0 ? "" : ", ",
                  linked.functions[i].module.c_str(),
                  linked.functions[i].name.c_str());
    }
    std::printf("]\n");
    return 0;
  }

  if (args[0] == "-d" || args[0] == "--disasm") {
    if (args.size() < 2) {
      std::fprintf(stderr, "usage: pcc --disasm <file.bc>\n");
      return 2;
    }
    LoadedProgram program;
    std::string error;
    if (!loadBytecodeFile(args[1], &program, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    disassemble(program, args[1]);
    return 0;
  }

  if (args[0] == "--exe") {
    std::vector<std::string> rest(args.begin() + 1, args.end());
    std::string buildDir;
    std::string libraryDir;
    std::string iconPath;
    std::string version;
    std::string description;
    bool missing = false;
    takeOption(&rest, "--build-dir", &buildDir, &missing);
    if (missing) {
      std::fprintf(stderr, "--build-dir needs a path\n");
      return 2;
    }
    missing = false;
    takeOption(&rest, "--lib-dir", &libraryDir, &missing);
    if (missing) {
      std::fprintf(stderr, "--lib-dir needs a path\n");
      return 2;
    }
    // ── 图标与版本信息 ──
    //
    // 三个都不给时产物与以前逐字节相同（没有 `.res` 输入）。给图标是
    // 最常见的那一条：没有它，每个 AiPy 产物在任务栏上都是同一个通用
    // exe 图标，用户分不清哪个是哪个程序。
    missing = false;
    takeOption(&rest, "--icon", &iconPath, &missing);
    if (missing) {
      std::fprintf(stderr, "--icon needs a path\n");
      return 2;
    }
    missing = false;
    takeOption(&rest, "--version", &version, &missing);
    if (missing) {
      std::fprintf(stderr, "--version needs a value like 1.2.3.4\n");
      return 2;
    }
    missing = false;
    takeOption(&rest, "--description", &description, &missing);
    if (missing) {
      std::fprintf(stderr, "--description needs a value\n");
      return 2;
    }
    if (rest.size() < 2) {
      std::fprintf(stderr,
                   "usage: pcc --exe <script.py> <app.exe> "
                   "[--build-dir <cmake build dir>] [--lib-dir <pylib dir>]\n"
                   "       [--icon <app.ico>] [--version <1.2.3.4>] "
                   "[--description <text>]\n");
      return 2;
    }
    return bundleMain(rest[0], rest[1], buildDir, libraryDir, iconPath, version,
                      description);
  }

  if (args[0] == "--bundle") {
    // 只拼装：把现成的 .bc 接到一个**最小链接**出的 launcher 尾部。
    //
    // 与 --exe 的区别是「不编译、不做按需链接」：给的是已经编好的字节码，
    // 产物里一个 pylib 符号都不点名。测试要用它造「字节码用了扩展但产物
    // 没链进来」的情况——那条路径在生产流程里不可达（打包总会链），
    // 但 VM 的「扩展函数没有链接进来」报错必须验。
    std::vector<std::string> rest(args.begin() + 1, args.end());
    std::string buildDir;
    std::string libraryDir;
    bool missing = false;
    takeOption(&rest, "--build-dir", &buildDir, &missing);
    if (missing) {
      std::fprintf(stderr, "--build-dir needs a path\n");
      return 2;
    }
    missing = false;
    takeOption(&rest, "--lib-dir", &libraryDir, &missing);
    if (missing) {
      std::fprintf(stderr, "--lib-dir needs a path\n");
      return 2;
    }
    if (rest.size() < 2) {
      std::fprintf(stderr,
                   "usage: pcc --bundle <file.bc> <out.exe> "
                   "[--build-dir <dir>] [--lib-dir <dir>]\n");
      return 2;
    }

    // lib-dir 与 --exe 同一条规则：给了就用，否则从 build-dir 推。
    if (!libraryDir.empty()) libraryDir = absolutePath(libraryDir);
    const bool distMode =
        !libraryDir.empty() &&
        fileExists(joinPath(joinPath(libraryDir, "lib"), "core.pylib"));
    if (buildDir.empty() && !distMode) {
      std::fprintf(stderr,
                   "cannot relink: pass --lib-dir (a directory containing "
                   "lib/core.pylib) or --build-dir\n");
      return 2;
    }
    if (libraryDir.empty()) libraryDir = dirName(buildDir);

    const std::string scratch =
        joinPath(tempDirectory(), "pcc_" + std::to_string(::GetCurrentProcessId()));
    ::CreateDirectoryA(scratch.c_str(), nullptr);
    const std::string bare = joinPath(scratch, "bare_launcher.exe");

    // 空模块表、空扩展表：产物里只有语言运行时 + launcher 入口。
    LinkResult linkResult;
    std::string error;
    if (!relink(buildDir, libraryDir, {}, bare, {}, &linkResult, &error,
                scratch)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }

    std::uint64_t size = 0;
    if (!bundleExecutable(bare, rest[0], rest[1], &size, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    std::printf("%s -> %s (%llu bytes)\n", rest[0].c_str(), rest[1].c_str(),
                static_cast<unsigned long long>(size));
    return 0;
  }

  if (args[0] == "--unbundle") {
    if (args.size() < 3) {
      std::fprintf(stderr, "usage: pcc --unbundle <app.exe> <out.bc>\n");
      return 2;
    }
    std::uint64_t size = 0;
    std::string error;
    if (!extractBytecode(args[1], args[2], &size, &error)) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    std::printf("%s -> %s (%llu bytes)\n", args[1].c_str(), args[2].c_str(),
                static_cast<unsigned long long>(size));
    return 0;
  }

  const std::string source = args[0];
  if (!fileExists(source)) {
    std::fprintf(stderr, "cannot find %s\n", source.c_str());
    return 2;
  }
  const std::string output =
      args.size() > 1 ? args[1] : stripExtension(source) + ".bc";

  Program program;
  std::string error;
  if (!compileFile(source, &program, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  if (!writeBytecode(program, output, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  std::printf("%s -> %s (%llu bytes, %d functions, %d module instructions)\n",
              source.c_str(), output.c_str(),
              static_cast<unsigned long long>(fileSize(output)),
              static_cast<int>(program.functions.size()),
              static_cast<int>(program.moduleCode.size()));
  return 0;
}

}  // namespace pcc
