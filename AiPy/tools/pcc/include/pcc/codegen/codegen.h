// 代码生成：AST → 字节码。
//
// ── 与 compiler.py 的关系 ──
//
// 这是 `tools/aipyic/compiler.py` 的逐段直译。判断移植是否正确的标准不是
// 「看着像」，而是**字节码逐字节相同**：同一份脚本，两个编译器产出的 .bc
// 必须完全一样。tests/check_compiler_parity.py 拿 Python 版当 oracle 守着它。
//
// ── 不复制 AST 的理由 ──
//
// Python 版用 `ast.NodeTransformer` 把方法体里的 `self.x` 改写成 `x`，再编译。
// 这里不复制树，而是靠解析期记下的 `Attribute.selfAttr` 加一个「当前在方法里」
// 的标记在生成时等价处理。槽号、指令序列都不变，省掉一次深拷贝。
//
// 但 `self.x` 只在方法体里有这个含义：模块级的 `self.x = 1` 在 Python 里
// 仍然报「不支持属性访问」。所以标记必须真的跟着编译上下文走，不能只看
// 语法形态。
#pragma once

#include "pcc/ast.h"

#include <cstdint>
#include <set>
#include <map>
#include <string>
#include <utility>
#include <deque>
#include <vector>

namespace pcc {

struct CompileError {
  std::string message;
  int line = 0;
  int col = 0;
};

// 一个函数的产出。
struct CompiledBlock {
  std::string name;
  std::vector<std::uint8_t> code;
  std::vector<std::pair<std::uint32_t, int>> lines;  // (offset, line)
  int paramCount = 0;
  int localCount = 0;
  // 默认值本身不进函数表：它们在**定义处**求值（CPython 的语义），结果存进
  // defaultSlot 这个隐藏全局槽，调用时按缺口取。把默认值编进函数表会让
  // 「定义时求值」变成「每次调用求值」。
  int defaultCount = 0;
  int defaultSlot = -1;
  // 每个具名参数一位：置位表示它有默认值。`def f(*, a=1, b)` 的默认值
  // 不连续，光靠「尾部个数」表达不出来。
  std::uint64_t defaultMask = 0;
  int varargSlot = -1;
  int kwargSlot = -1;
  int kwonlyStart = -1;
  // 位置-only 参数个数（`def f(a, b, /, c)` 里是 2）。
  int posonlyCount = 0;
  // 具名参数的名字，按槽号排列（*args / **kwargs 不在其中）。
  std::vector<std::string> paramNames;
  // 闭包捕获值的起始局部槽；-1 表示不捕获。
  int captureStart = -1;
  // 函数体里有 `yield`：调用它得到生成器，不是返回值。
  bool isGenerator = false;
  // `async def`：调用它得到协程，`await` 才驱动它跑。
  bool isCoroutine = false;
};

// 常量。类型与值分开存，写二进制时按类型序列化。
struct Constant {
  ConstKind kind = ConstKind::None;
  long long intValue = 0;
  double floatValue = 0.0;
  std::string strValue;
};

// 完整编译结果，字段与 pack.py 读的那份 dict 一一对应。
struct Program {
  std::string moduleName;
  std::vector<std::uint8_t> moduleCode;
  std::vector<std::pair<std::uint32_t, int>> moduleLines;
  int moduleLocalCount = 0;
  int globalCount = 0;
  std::vector<std::string> globals;  // 按槽号排列
  std::vector<Constant> consts;
  std::vector<CompiledBlock> functions;
  std::vector<std::string> imports;
  std::vector<std::string> extensions;
  std::vector<std::string> builtins;
  // 脚本里有没有 `class X(Activity)`。
  //
  // 打包时据此决定产物子系统：有界面就是 GUI 程序（双击不弹控制台），
  // 没有就是控制台程序（双击弹出控制台看输出）。这是编译器唯一知道的
  // 「这是不是一个图形界面应用」的信号——`Activity` 是语言里唯一的类形态。
  //
  // 不进字节码：字节码格式要与 Python 版逐字节一致，而 Python 版没有这个
  // 概念。它只在 C++ 编译期到打包期之间传递。
  bool hasActivity = false;
};

// 一个被 `import` 进来的本地模块要预先知道的全部事实。
//
// ── 为什么是静态声明而不是运行期加载 ──
//
// AiPy 的打包模型是「一个 exe = 一份字节码」，没有文件系统模块查找、也没有
// 解释器去跑第二个文件。所以 `import pkg.mod` 必须在**编译期**就解析成
// 「那个文件里有哪些顶层名字」。这份声明是编译期与 codegen 之间的契约：
// 它只说「有什么」，不说「在哪」——写文件的那一层（cli.cpp）负责读源码。
struct ModuleDecl {
  // 点分模块名（`shop.model`），与脚本里写的一模一样。
  std::string name;
  // 这个模块里可以直接导入的顶层名字：def / class 名，以及模块级赋值过的
  // 变量名。`from pkg.mod import X` 拿它校验 X 真的存在。
  std::vector<std::string> exports;
  // exports 里哪些是**类**。
  //
  // 单独列出是因为「X 是类」与「X 是函数」在调用点上编法不同：类是
  // LOAD_GLOBAL + INSTANTIATE，函数是 CALL + 函数号。只给一个名字清单
  // 无法区分，而靠「函数表里查得到吗」来推断会把类错编成 CALL_EXT
  // （症状是运行期报「扩展函数 X 没有链接进来」）。
  std::vector<std::string> classes;
};

class CodeGen {
 public:
  CodeGen(std::string filename, std::string moduleName);

  // 登记一个能被 import 的本地模块。必须在 compile() 之前调用。
  //
  // ── 为什么模块名要前缀化 ──
  //
  // 所有模块共用一份全局槽表（VM 的 globals 是进程级的，见 vm.h）。两个
  // 模块都有 `count = 0` 时，不前缀化就会撞到同一个槽——症状是
  // 「import 之后主脚本的计数器被依赖模块悄悄改了」，而那是最难查的一类
  // 串扰。前缀化让每个模块的名字天然互斥，代价是 globalNames 里出现
  // `shop.model.count` 这种带点的名字（脚本看不到，只有热加载与调试看）。
  void declareModule(const ModuleDecl& declaration);

  // 成功返回 true。失败时 error() 里有带位置的错误。
  bool compile(const Node& module);
  const Program& program() const { return program_; }
  const CompileError& error() const { return error_; }

  // 编译一个**被 import 的模块**的模块级代码，追加到当前输出流。
  //
  // 可以多次调用，顺序即依赖顺序。每次调用前后自动保存/恢复编译器状态，
  // 所以依赖模块之间、以及依赖模块与主模块之间互不影响（函数名冲突除外，
  // 那个由名称前缀解决）。
  //
  // ── 为什么依赖模块和主模块共用一次编译 ──
  //
  // 因为它们是同一份字节码里的同一段模块级代码。`pkg.mod` 里 `total = 0`
  // 与主模块里的读取必须落在同一个槽，所以两边必须用同一个 CodeGen 实例
  // 分配槽号、同一个常量池。分开编再链接会多出一层「槽号重定位」，而那
  // 一层正是最容易错的地方。
  bool compileImportedModule(const Node& module, const std::string& moduleName);

  // 主模块名（`__main__` 级别的报错用）。依赖模块名以它为前缀。
  void setModulePrefix(const std::string& prefix) { modulePrefix_ = prefix; }
  const std::string& modulePrefix() const { return modulePrefix_; }

 private:
  struct Block {
    std::string name;
    std::vector<std::uint8_t> code;
    std::vector<std::pair<std::uint32_t, int>> lines;
    int paramCount = 0;
    int localCount = 0;
    int defaultCount = 0;
    int defaultSlot = -1;
    // 每个具名参数一位：置位表示它有默认值。`def f(*, a=1, b)` 的默认值
    // 不连续，光有「尾部个数」表达不出来。
    std::uint64_t defaultMask = 0;
    int varargSlot = -1;
    int kwargSlot = -1;
    int kwonlyStart = -1;
    // 位置-only 参数个数（`def f(a, b, /, c)` 里是 2）。
    int posonlyCount = 0;
    // 闭包捕获值的起始局部槽；-1 表示不捕获。
    int captureStart = -1;
    // 函数体里有 `yield`：调用它得到生成器，不是返回值。
    bool isGenerator = false;
    // `async def`：调用它得到协程，`await` 才驱动它跑。
    bool isCoroutine = false;
    // lambda 捕获的外层名字，顺序与 MAKE_FUNCTION 压栈一致。
    std::vector<std::string> captures;
    // 槽里存的是「单元」（单元素列表）的名字。父函数里是被内层引用的
    // 局部量，子函数里是从外层捕获来的自由变量。读写走 LOAD_CELL /
    // STORE_CELL，于是内层的写能传回外层（nonlocal 与自递归靠这条）。
    std::vector<std::string> cellNames;
    // 需要从外层捕获的名字，顺序即捕获槽顺序（也是 MAKE_FUNCTION 压栈顺序）。
    std::vector<std::string> captureNames;
    std::vector<std::string> localNames;  // 槽号 → 名字
  };

  struct LoopFrame {
    int continueTarget = 0;
    std::vector<int> breakFixups;
    bool isFor = false;
  };

  struct FunctionEntry {
    const Node* node = nullptr;
    int blockIndex = -1;
    bool isMethod = false;
    std::set<std::string> selfAssigned;
  };

  // ── 发射（emit.cpp）──
  void emit(const char* op, const Node& node);
  void emitU8(int value);
  void emitU16(int value);
  void patchU16(std::size_t at, int value);
  void emitOpNoLine(const char* op);
  int slotOf(const std::string& name);
  int allocSlot();
  int slotOfIn(Block* block, const std::string& name);

  bool fail(const std::string& message, int line, int col);
  bool failAt(const std::string& message, const Node& node);

  // ── 池与下标（emit.cpp）──
  int extensionIndex(const std::string& qualified);
  int builtinIndex(const std::string& name);
  int constIndexOfInt(long long value);
  int constIndexOfFloat(double value);
  int constIndexOfStr(const std::string& value);
  int constIndexOfBytes(const std::string& value);
  int constIndexOfEllipsis();
  int globalSlot(const std::string& name);
  // 读一个**已经带模块前缀**的全局名（`from m import X` 里的 `m.X`）。
  //
  // 不能直接用 globalSlot：它会再拼一次当前模块前缀，于是依赖模块里的
  // `from a import X` 变成 `b.a.X`——一个从未被赋值的槽，读出来是 None。
  // 症状是「这个类型没有方法 X（接收者是 None）」或 `'NoneType' object is
  // not callable`，而报错指向调用点。主模块前缀为空时两条完全一样，
  // 所以这个缺陷只在「依赖模块内部再 import」时露头。
  int qualifiedSlot(const std::string& name);
  int functionIndex(const std::string& name) const;
  // 把点分名开头的模块别名换成真实模块名：`import shop.model as m` 之后
  // `m.make` 要解析成 `shop.model.make`。没有别名时原样返回。
  //
  // 只换**第一段**且只换一次：`m` → `shop.model`，`m.deep.x` →
  // `shop.model.deep.x`。别名不会互相指向（`import a as b` 之后再
  // `import b as c` 在本地模块里无法表达），所以不必迭代到不动点。
  std::string expandModuleAliases(const std::string& chain) const;
  // 不做「被装饰就跳过」过滤的原始查表：装饰器应用处要拿到真正的函数号。
  int rawFunctionIndex(const std::string& name) const;

  // ── 作用域（scope.cpp）──
  bool isLocal(const std::string& name) const;
  void nameTarget(const std::string& name, const Node& node);
  void nameStore(const std::string& name, const Node& node);
  // selfNames：是否把 `self.x` 当名字 `x`。只有方法体里为真——模块级的
  // `self.x = 1` 在 Python 里依旧是「不支持属性访问」。
  std::vector<std::string> targetNames(const Node& target, bool selfNames) const;
  std::vector<std::string> assignedNames(const Node& node, bool selfNames) const;
  static void collectGlobals(const Node& node, std::set<std::string>* out);
  static void collectSelfAssigned(const Node& node, std::set<std::string>* out);
  // 按 `ast.walk` 的 BFS 顺序收集赋值目标：槽号顺序取决于它，
  // 换个遍历顺序就会产出不同的字节码。
  void collectAssigned(const Node& node, bool selfNames,
                       std::vector<std::pair<std::string, const Node*>>* out)
      const;
  // 与 collectAssigned 同形，但把 `for` 变量、`with ... as`、`except ... as`
  // 也算进来。它只用于**占局部槽**；漏写 global 的检查仍用 collectAssigned
  // ——两条判据的覆盖范围故意不同，见 scope.cpp 里 bindingTargets 的注释。
  void collectBindings(const Node& node, bool selfNames,
                       std::vector<std::pair<std::string, const Node*>>* out)
      const;

  // ── 模块与函数（module.cpp）──
  bool compileModule(const Node& module);
  bool expandActivity(const Node& classNode, std::vector<const Node*>* body);
  bool registerFunction(const Node& node);
  // `def` 与 `async def` 在登记/编译上走同一条路，只在「造协程」上不同。
  static bool isFunctionNode(const Node& node) {
    return node.kind == Kind::FunctionDef ||
           node.kind == Kind::AsyncFunctionDef;
  }
  // 把 Arguments 节点变成函数的槽布局（参数、默认值、vararg/kwarg）。
  bool buildSignature(const Node& node, const std::string& name, bool isMethod,
                      Block* out, std::uint64_t* mask, int* defaultTotal);
  // lambda 体里引用的外层名字（按首次出现去重）。
  void collectLambdaCaptures(const Node& body,
                             const std::vector<std::string>& params,
                             std::vector<std::string>* out) const;
  bool compileFunctionBody(const Node& node);
  // 把默认参数值在定义处求值，存进函数自己的隐藏全局槽。
  bool emitDefaultValues(const Node& node, Block& block);
  // 嵌套函数：递归登记 `<外层>.<名字>……`，算出每个的函数自由变量，
  // 并在父块里为被引用的局部量登记「单元」。
  bool registerNestedFunctions(const Node& fnNode, const std::string& qualified,
                               Block* parent);
  // 收集 body 要跨作用域读取的名字（自由变量），顺序即捕获槽顺序。
  void collectFreeNames(const Node& body, const Block& self, const Block& parent,
                        std::vector<std::string>* out) const;
  // 这个名字在本块里是否走「单元」（LOAD_CELL / STORE_CELL）。
  bool loadsCell(const std::string& name) const;
  int cellSlot(const std::string& name);
  // 按函数表名字编函数体（嵌套 def 用；名字是 `<外层>.<本层>`）。
  bool compileFunctionBodyByIndex(const std::string& qualified);
  // 造一个函数值并压栈：先压捕获（单元对象），再 MAKE_FUNCTION。
  bool emitFunctionValue(int index, const Node& node);
  // 嵌套 def 的定义处：求值默认值、压捕获、MAKE_FUNCTION、应用装饰器、存名字。
  bool nestedDefStatement(const Node& node);
  // 按函数号求值默认参数（嵌套 def 用；名字不唯一，不能按 node.text 查）。
  bool emitDefaultValuesFor(const Node& node, int index);
  // lambda 表达式：登记一个隐藏函数，返回函数下标；函数体进待编译队列。
  int registerLambda(const Node& node);
  // lambda 的默认值在定义处求值，与 def 同构（节点形状不同）。
  bool emitLambdaDefaults(const Node& node, const Block& callee);
  // 应用装饰器：`@a @b def f` 就是 `f = a(b(f))`。
  bool applyDecorators(const Node& node);
  // 类成员的装饰器：栈顶已有函数值，就地应用（含 static/classmethod 包装）。
  bool applyMemberDescriptors(const Node& member);
  // 编函数体。类方法的函数表名是 `<类>.<方法>`，用 qualifiedName 指定。
  bool compileFunctionBody(const Node& node, const std::string& qualifiedName);
  // 普通 Python 类：方法登记成 `<类>.<方法>`，类定义处发 MAKE_CLASS。
  bool registerClassMethods(const Node& classNode);
  bool compileClass(const Node& classNode);
  // 编译所有待编译的 lambda 函数体（在模块级语句之前做完）。
  bool compilePendingLambdas();

  // ── 语句（statements.cpp）──
  bool statement(const Node& node);
  bool withStatement(const Node& node);
  void emitWithExits(const Node& node);
  bool ifChain(const Node& node);
  bool assignTarget(const Node& target, const Node& node);
  bool augmented(const Node& node);
  bool matchCodegen(const Node& node);
  bool forLoop(const Node& node);
  bool importStatement(const Node& node);
  bool raiseStatement(const Node& node);
  bool assertStatement(const Node& node);
  bool deleteStatement(const Node& node);
  bool tryStatement(const Node& node);

  // ── 表达式（expressions.cpp）──
  bool expr(const Node& node);
  // 读一个名字。`self.x` 在方法体里等价于 `x`，所以两条路径共用这一份。
  bool nameRead(const std::string& name, const Node& node);
  bool sliceExpr(const Node& node, const Node& parent);
  // 脚本函数调用：签名已知，关键字参数在编译期重排成位置顺序。
  bool callScript(const Node& node, int index);
  // 签名含可变参数或实参有 `*`/`**` 展开：走 CALL_DYN，由 VM 绑定。
  bool callDynamic(const Node& node, int index);
  // 按值调用的实参编码（调用方先压可调用值）。
  bool callValueArgs(const Node& node);
  bool call(const Node& node);
  bool constant(const Node& node);

  // ── 算子映射（operators.cpp）──
  int binopOf(Kind op, const Node& node);
  int cmpopOf(Kind op, const Node& node);
  int unopOf(Kind op, const Node& node);

  // `self.x` 是否等价于名字 `x`：只在方法体内成立。
  bool isSelfName(const Node& node) const {
    return inMethod_ && node.kind == Kind::Attribute && node.selfAttr;
  }

  std::string filename_;
  Program program_;
  CompileError error_;

  Block module_;
  Block* block_ = &module_;

  // deque 而不是 vector：registerLambda 会在**编译某个函数体的中途**
  // 追加新函数，而 block_ 正指向 blocks_ 里的元素。vector 扩容会让那个
  // 指针悬空，后续指令写进已释放内存——症状是函数体变成空的。
  std::deque<Block> blocks_;
  std::deque<FunctionEntry> functions_;  std::vector<std::string> functionNames_;
  // 等待编译函数体的 lambda：登记时只知道签名，函数体要等模块级代码
  // 编到那一句时才编（与 def 一样，函数名与全局槽必须先就位）。
  std::vector<int> pendingLambdas_;
  // 嵌套 def 的函数表名（`<外层>.<本层>`），按登记顺序，供函数体编译。
  std::vector<std::string> nestedFunctionNames_;
  int lambdaCounter_ = 0;
  // 带装饰器的 def：这个名字在运行期装的是装饰器返回的值，不再是「脚本
  // 函数」。按名查函数号时要跳过它，调用得走 CALL_VALUE。
  std::set<std::string> decoratedNames_;
  // 普通 Python 类的类名。`A()` 据此发 INSTANTIATE 而不是按值调用。
  std::set<std::string> classNames_;
  // 每个类有哪些方法名（编译期校验 `A.x` 用不到，但保留给诊断）。
  std::map<std::string, std::set<std::string>> classMethodNames_;
  // `<类>.<方法>` → 类名。函数体编译时要据此决定 self 的处理。
  std::map<std::string, std::string> functionClass_;
  // 当前正在编译的方法所属的类；空表示不在方法里。`super()` 需要它。
  std::string currentClass_;

  std::vector<std::string> globalOrder_;
  std::set<std::string> globalsSet_;
  // 已经**编译过**的模块级赋值。与 globalsSet_（预扫描，全部模块级名字）
  // 不同：CPython 的名字解析按执行顺序，`int = 5` 写在后面时前面的 `int`
  // 仍是内建。判「同名变量是否遮蔽类型名」必须用这个。
  std::set<std::string> assignedSoFar_;

  std::vector<LoopFrame> loopStack_;
  std::vector<int> withStack_;

  std::vector<std::string> imported_;
  std::vector<std::string> extensions_;
  std::vector<std::string> usedBuiltins_;
  std::vector<Constant> consts_;

  // ── 本地模块 import ──
  //
  // 模块名 → 声明。声明来自编译期预扫描（cli.cpp 读源码、取顶层名字），
  // 这里只用它校验 `from m import X` 里的 X 真的导出过，以及判断一个
  // 点分名到底是不是模块。
  std::map<std::string, ModuleDecl> modules_;
  // 当前正在编译哪个模块。空表示主模块。依赖模块编译时设成它的点分名，
  // 于是 globalSlot / 函数登记都会带上 `<模块名>.` 前缀。
  std::string modulePrefix_;
  // `from m import X` / `import m` 之后，脚本里那个短名要解析到哪。
  //
  // `('Money', 'shop.model.Money')`、`('shop.model', 'shop.model')`。
  // 只在导入它的那个模块内有效，所以编译依赖模块前后要保存/恢复。
  std::map<std::string, std::string> aliasToGlobal_;
  // 别名里哪些指向**类**。`from shop.model import Point` 之后 `Point(1, 2)`
  // 要走 INSTANTIATE，而不能当成函数或扩展调用。
  std::set<std::string> aliasClasses_;
  // 模块别名 → 真实模块名：`import shop.model as m` 写的是
  // `moduleAliases_["m"] = "shop.model"`。
  //
  // 与 aliasToGlobal_ 是两件事：那张表记「这个短名对应哪个全局槽」，而
  // 本地模块**没有**「模块对象」这样的槽——`shop.model` 只是个名字前缀。
  // 把 `m` 也塞进 aliasToGlobal_ 会让 `m` 读成一个不存在的全局槽（运行期
  // 得到 None），然后 `m.Thing()` 在那上面取属性。所以模块别名单独一张表，
  // 由 dottedName 的解析方展开成真实模块名。
  std::map<std::string, std::string> moduleAliases_;
  // pylib 的短名 → 限定名。`from os.fileassoc import register` 之后
  // `register(...)` 要编成 `os.fileassoc.register` 的 CALL_EXT，
  // 而不是一个叫 register 的裸名（裸名表里没有它）。
  std::map<std::string, std::string> aliasToExtension_;


  bool inMethod_ = false;
  bool failed_ = false;
};

}  // namespace pcc
