// 轻量 Thompson NFA 正则子集：字面量、.、字符类、分组、分支、量词、^/$ 与 \\b。
// 供 CodeEditor 语法高亮与 MarkdownPreview 自定义语法共用，无需 std::regex。
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aipy {
namespace ui {

class MiniRegex {
 public:
  bool compile(const std::string& pattern, bool ignoreCase) {
    insts_.clear();
    classes_.clear();
    ignoreCase_ = ignoreCase;
    pos_ = 0;
    failed_ = false;
    groupCount_ = 0;
    pattern_ = pattern;
    std::shared_ptr<Node> root = parseAlt();
    if (!root || failed_) return false;
    Frag frag = compileNode(*root);
    if (failed_ || frag.start < 0) return false;
    // 捕获槽 0/1 对应整体匹配，其余用户分组占 2*g / 2*g+1。
    frag = saveAfter(1, std::move(frag));
    frag = saveBefore(0, std::move(frag));
    const int match = push(Inst{Op::Match, 0, 0, 0, -1});
    patch(frag.outs, match);
    start_ = frag.start;
    return true;
  }

  int captureCount() const { return groupCount_; }

  // 块只从当前行开始，在首个能完成匹配的行末收束，避免把相邻两块合并。
  enum class Scope { Text, Block };

  // 带捕获分组的匹配：outGroups[0] 为整体匹配，[g] 为第 g 个分组。
  bool findGroups(const std::string& text, std::size_t from,
                  std::size_t* outStart, std::size_t* outEnd,
                  std::vector<std::pair<int, int>>* outGroups,
                  Scope scope = Scope::Text) const {
    if (insts_.empty() || start_ < 0 || from > text.size()) return false;
    const bool block = scope == Scope::Block;
    const int slots = 2 * (groupCount_ + 1);
    for (std::size_t start = from; start <= text.size(); ++start) {
      if (block && start < text.size() && text[start] == '\n') break;
      std::vector<CaptureThread> cur;
      std::vector<unsigned char> seen(insts_.size(), 0);
      std::vector<int> initCaps(static_cast<std::size_t>(slots), -1);
      addStateCaps(&cur, &seen, start_, start, text, initCaps, block);
      int bestEnd = -1;
      std::vector<int> bestCaps;
      auto record = [&](const std::vector<CaptureThread>& list, int endPos) {
        for (const CaptureThread& t : list) {
          if (insts_[static_cast<std::size_t>(t.pc)].op == Op::Match) {
            bestEnd = endPos;
            bestCaps = t.caps;
            break;
          }
        }
      };
      record(cur, static_cast<int>(start));
      std::size_t pos = start;
      while (pos < text.size() && !cur.empty()) {
        if (block && bestEnd >= 0 && text[pos] == '\n') break;
        std::vector<CaptureThread> next;
        std::vector<unsigned char> seen2(insts_.size(), 0);
        const unsigned char ch = static_cast<unsigned char>(text[pos]);
        for (const CaptureThread& t : cur) {
          const Inst& in = insts_[static_cast<std::size_t>(t.pc)];
          if (matches(in, ch)) {
            addStateCaps(&next, &seen2, in.x, pos + 1, text, t.caps, block);
          }
        }
        cur.swap(next);
        ++pos;
        record(cur, static_cast<int>(pos));
      }
      if (bestEnd >= 0) {
        *outStart = start;
        *outEnd = static_cast<std::size_t>(bestEnd);
        if (outGroups != nullptr) {
          outGroups->assign(static_cast<std::size_t>(groupCount_ + 1),
                            std::make_pair(-1, -1));
          for (int g = 0; g <= groupCount_; ++g) {
            const std::size_t aSlot = static_cast<std::size_t>(2 * g);
            const std::size_t bSlot = aSlot + 1;
            const int a =
                aSlot < bestCaps.size() ? bestCaps[aSlot] : -1;
            const int b =
                bSlot < bestCaps.size() ? bestCaps[bSlot] : -1;
            if (a >= 0 && b >= a) {
              (*outGroups)[static_cast<std::size_t>(g)] =
                  std::make_pair(a, b);
            }
          }
        }
        return true;
      }
    }
    return false;
  }

  bool find(const std::string& text, std::size_t from,
            std::size_t* outStart, std::size_t* outEnd) const {
    if (insts_.empty() || start_ < 0 || from > text.size()) return false;
    for (std::size_t start = from; start <= text.size(); ++start) {
      std::vector<int> cur;
      std::vector<unsigned char> seen(insts_.size(), 0);
      addState(&cur, &seen, start_, start, text);
      int best = -1;
      for (int idx : cur) {
        if (insts_[static_cast<std::size_t>(idx)].op == Op::Match) {
          best = static_cast<int>(start);
          break;
        }
      }
      std::size_t pos = start;
      while (pos < text.size() && !cur.empty()) {
        std::vector<int> next;
        std::vector<unsigned char> seen2(insts_.size(), 0);
        const unsigned char ch = static_cast<unsigned char>(text[pos]);
        for (int idx : cur) {
          const Inst& in = insts_[static_cast<std::size_t>(idx)];
          if (matches(in, ch)) addState(&next, &seen2, in.x, pos + 1, text);
        }
        cur.swap(next);
        ++pos;
        for (int idx : cur) {
          if (insts_[static_cast<std::size_t>(idx)].op == Op::Match) {
            best = static_cast<int>(pos);
            break;
          }
        }
      }
      if (best >= 0) {
        *outStart = start;
        *outEnd = static_cast<std::size_t>(best);
        return true;
      }
    }
    return false;
  }

 private:
  enum class Op {
    Char, Any, Class, Split, Jmp, Save, Match, Bol, Eol, WordB, NotWordB
  };
  struct Inst {
    Op op = Op::Match;
    unsigned char ch = 0;
    int x = 0;
    int y = 0;
    int cls = -1;
  };
  struct CharClass {
    bool negate = false;
    std::vector<std::pair<unsigned char, unsigned char>> ranges;
  };
  struct Node {
    enum class Type {
      Empty, Char, Any, Class, Seq, Alt, Repeat, Group, Bol, Eol, WordB,
      NotWordB
    };
    Type type = Type::Empty;
    unsigned char ch = 0;
    int cls = -1;
    int min = 1;
    int max = 1;
    int group = 0;
    std::vector<std::shared_ptr<Node>> kids;
  };
  struct CaptureThread {
    int pc = -1;
    std::vector<int> caps;
  };
  struct Frag {
    int start = -1;
    std::vector<std::pair<int, int>> outs;  // (指令下标, 0=x / 1=y)
  };

  std::vector<Inst> insts_;
  std::vector<CharClass> classes_;
  bool ignoreCase_ = false;
  std::string pattern_;
  std::size_t pos_ = 0;
  bool failed_ = false;
  int start_ = -1;
  int groupCount_ = 0;

  int push(const Inst& inst) {
    insts_.push_back(inst);
    return static_cast<int>(insts_.size()) - 1;
  }

  void patch(const std::vector<std::pair<int, int>>& outs, int target) {
    for (const auto& hole : outs) {
      if (hole.first < 0 ||
          hole.first >= static_cast<int>(insts_.size())) {
        continue;
      }
      Inst& inst = insts_[static_cast<std::size_t>(hole.first)];
      if (hole.second == 0) {
        inst.x = target;
      } else {
        inst.y = target;
      }
    }
  }

  Frag concat(Frag a, Frag b) {
    patch(a.outs, b.start);
    Frag out;
    out.start = a.start;
    out.outs = std::move(b.outs);
    return out;
  }

  Frag compileStar(const Node& child) {
    const int split = push(Inst{Op::Split, 0, 0, 0, -1});
    Frag body = compileNode(child);
    insts_[static_cast<std::size_t>(split)].x = body.start;
    patch(body.outs, split);
    Frag out;
    out.start = split;
    out.outs.push_back(std::make_pair(split, 1));
    return out;
  }

  Frag compileOptional(const Node& child) {
    const int split = push(Inst{Op::Split, 0, 0, 0, -1});
    Frag body = compileNode(child);
    insts_[static_cast<std::size_t>(split)].x = body.start;
    Frag out;
    out.start = split;
    out.outs = std::move(body.outs);
    out.outs.push_back(std::make_pair(split, 1));
    return out;
  }

  Frag compileEmpty() {
    const int jmp = push(Inst{Op::Jmp, 0, 0, 0, -1});
    Frag out;
    out.start = jmp;
    out.outs.push_back(std::make_pair(jmp, 0));
    return out;
  }

  // Save 指令用 x 存捕获槽号、y 存后续指令；out hole 放在 y 上供 patch 回填。
  Frag saveBefore(int slot, Frag inner) {
    const int idx = push(Inst{Op::Save, 0, slot, inner.start, -1});
    Frag out;
    out.start = idx;
    out.outs = std::move(inner.outs);
    return out;
  }

  Frag saveAfter(int slot, Frag inner) {
    const int idx = push(Inst{Op::Save, 0, slot, -1, -1});
    patch(inner.outs, idx);
    Frag out;
    out.start = inner.start;
    out.outs.push_back(std::make_pair(idx, 1));
    return out;
  }

  Frag compileNode(const Node& node) {
    switch (node.type) {
      case Node::Type::Char: {
        const int idx = push(Inst{Op::Char, node.ch, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::Any: {
        const int idx = push(Inst{Op::Any, 0, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::Class: {
        const int idx = push(Inst{Op::Class, 0, 0, 0, node.cls});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::Bol: {
        const int idx = push(Inst{Op::Bol, 0, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::Eol: {
        const int idx = push(Inst{Op::Eol, 0, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::WordB: {
        const int idx = push(Inst{Op::WordB, 0, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::NotWordB: {
        const int idx = push(Inst{Op::NotWordB, 0, 0, 0, -1});
        return Frag{idx, {{idx, 0}}};
      }
      case Node::Type::Empty:
        return compileEmpty();
      case Node::Type::Group: {
        if (node.kids.empty()) return compileEmpty();
        Frag inner = compileNode(*node.kids[0]);
        inner = saveAfter(2 * node.group + 1, std::move(inner));
        return saveBefore(2 * node.group, std::move(inner));
      }
      case Node::Type::Seq: {
        if (node.kids.empty()) return compileEmpty();
        Frag out = compileNode(*node.kids[0]);
        for (std::size_t i = 1; i < node.kids.size(); ++i) {
          out = concat(std::move(out), compileNode(*node.kids[i]));
        }
        return out;
      }
      case Node::Type::Alt: {
        if (node.kids.empty()) return compileEmpty();
        Frag out = compileNode(*node.kids[0]);
        for (std::size_t i = 1; i < node.kids.size(); ++i) {
          Frag branch = compileNode(*node.kids[i]);
          const int split = push(Inst{Op::Split, 0, out.start, branch.start, -1});
          out.start = split;
          for (const auto& hole : branch.outs) out.outs.push_back(hole);
        }
        return out;
      }
      case Node::Type::Repeat: {
        if (node.kids.empty()) return compileEmpty();
        const Node& child = *node.kids[0];
        Frag out = compileEmpty();
        bool has = false;
        const int minCount = std::max(0, node.min);
        for (int i = 0; i < minCount; ++i) {
          Frag part = compileNode(child);
          out = has ? concat(std::move(out), std::move(part)) : std::move(part);
          has = true;
        }
        if (node.max < 0) {
          Frag star = compileStar(child);
          out = has ? concat(std::move(out), std::move(star)) : std::move(star);
        } else {
          const int extra = std::max(0, node.max - minCount);
          for (int i = 0; i < extra; ++i) {
            Frag opt = compileOptional(child);
            out = has ? concat(std::move(out), std::move(opt)) : std::move(opt);
            has = true;
          }
        }
        return out;
      }
    }
    return compileEmpty();
  }

  bool isWordByte(unsigned char ch) const {
    return ch == '_' || std::isalnum(ch) != 0 || ch >= 0x80u;
  }

  bool boundaryAt(const std::string& text, std::size_t pos) const {
    const bool left = pos > 0 &&
                      isWordByte(static_cast<unsigned char>(text[pos - 1]));
    const bool right = pos < text.size() &&
                       isWordByte(static_cast<unsigned char>(text[pos]));
    return left != right;
  }

  void addState(std::vector<int>* out, std::vector<unsigned char>* seen,
                int idx, std::size_t pos, const std::string& text) const {
    if (idx < 0 || idx >= static_cast<int>(insts_.size())) return;
    if ((*seen)[static_cast<std::size_t>(idx)]) return;
    (*seen)[static_cast<std::size_t>(idx)] = 1;
    const Inst& in = insts_[static_cast<std::size_t>(idx)];
    switch (in.op) {
      case Op::Split:
        addState(out, seen, in.x, pos, text);
        addState(out, seen, in.y, pos, text);
        return;
      case Op::Jmp:
        addState(out, seen, in.x, pos, text);
        return;
      case Op::Save:
        addState(out, seen, in.y, pos, text);
        return;
      case Op::Bol:
        if (pos == 0) addState(out, seen, in.x, pos, text);
        return;
      case Op::Eol:
        if (pos == text.size()) addState(out, seen, in.x, pos, text);
        return;
      case Op::WordB:
        if (boundaryAt(text, pos)) addState(out, seen, in.x, pos, text);
        return;
      case Op::NotWordB:
        if (!boundaryAt(text, pos)) addState(out, seen, in.x, pos, text);
        return;
      default:
        out->push_back(idx);
        return;
    }
  }

  void addStateCaps(std::vector<CaptureThread>* out,
                    std::vector<unsigned char>* seen, int idx,
                    std::size_t pos, const std::string& text,
                    const std::vector<int>& caps, bool lineAnchors) const {
    if (idx < 0 || idx >= static_cast<int>(insts_.size())) return;
    if ((*seen)[static_cast<std::size_t>(idx)]) return;
    (*seen)[static_cast<std::size_t>(idx)] = 1;
    const Inst& in = insts_[static_cast<std::size_t>(idx)];
    auto follow = [&](int target) {
      addStateCaps(out, seen, target, pos, text, caps, lineAnchors);
    };
    switch (in.op) {
      case Op::Split:
        follow(in.x);
        follow(in.y);
        return;
      case Op::Jmp:
        follow(in.x);
        return;
      case Op::Save: {
        std::vector<int> nextCaps = caps;
        if (in.x >= 0 && in.x < static_cast<int>(nextCaps.size())) {
          nextCaps[static_cast<std::size_t>(in.x)] =
              static_cast<int>(pos);
        }
        addStateCaps(out, seen, in.y, pos, text, nextCaps, lineAnchors);
        return;
      }
      case Op::Bol:
        if (pos == 0 || (lineAnchors && text[pos - 1] == '\n')) follow(in.x);
        return;
      case Op::Eol:
        if (pos == text.size() || (lineAnchors && text[pos] == '\n')) {
          follow(in.x);
        }
        return;
      case Op::WordB:
        if (boundaryAt(text, pos)) follow(in.x);
        return;
      case Op::NotWordB:
        if (!boundaryAt(text, pos)) follow(in.x);
        return;
      default:
        out->push_back(CaptureThread{idx, caps});
        return;
    }
  }

  bool matches(const Inst& in, unsigned char ch) const {
    switch (in.op) {
      case Op::Char: {
        if (!ignoreCase_) return in.ch == ch;
        return std::tolower(in.ch) == std::tolower(ch);
      }
      case Op::Any:
        return ch != '\n' && ch != '\r';
      case Op::Class: {
        if (in.cls < 0 ||
            in.cls >= static_cast<int>(classes_.size())) {
          return false;
        }
        const CharClass& cls = classes_[static_cast<std::size_t>(in.cls)];
        auto hit = [&](unsigned char c) {
          for (const auto& range : cls.ranges) {
            if (c >= range.first && c <= range.second) return true;
          }
          return false;
        };
        bool found = hit(ch);
        if (!found && ignoreCase_) {
          found = hit(static_cast<unsigned char>(std::tolower(ch))) ||
                  hit(static_cast<unsigned char>(std::toupper(ch)));
        }
        return cls.negate ? !found : found;
      }
      default:
        return false;
    }
  }

  char peek() const {
    return pos_ < pattern_.size() ? pattern_[pos_] : '\0';
  }

  std::shared_ptr<Node> parseAlt() {
    std::shared_ptr<Node> left = parseSeq();
    while (!failed_ && peek() == '|') {
      ++pos_;
      std::shared_ptr<Node> right = parseSeq();
      auto node = std::make_shared<Node>();
      node->type = Node::Type::Alt;
      node->kids.push_back(left);
      node->kids.push_back(right);
      left = node;
    }
    return left;
  }

  std::shared_ptr<Node> parseSeq() {
    auto node = std::make_shared<Node>();
    node->type = Node::Type::Seq;
    while (!failed_ && pos_ < pattern_.size() && peek() != ')' &&
           peek() != '|') {
      std::shared_ptr<Node> part = parseRepeat();
      if (part) node->kids.push_back(part);
    }
    if (node->kids.empty()) {
      auto empty = std::make_shared<Node>();
      empty->type = Node::Type::Empty;
      return empty;
    }
    if (node->kids.size() == 1) return node->kids[0];
    return node;
  }

  std::shared_ptr<Node> parseRepeat() {
    std::shared_ptr<Node> node = parseAtom();
    while (!failed_ && pos_ < pattern_.size()) {
      const char ch = peek();
      int minCount = 1;
      int maxCount = 1;
      bool quant = false;
      if (ch == '*') {
        ++pos_;
        minCount = 0;
        maxCount = -1;
        quant = true;
      } else if (ch == '+') {
        ++pos_;
        minCount = 1;
        maxCount = -1;
        quant = true;
      } else if (ch == '?') {
        ++pos_;
        minCount = 0;
        maxCount = 1;
        quant = true;
      } else if (ch == '{') {
        const std::size_t save = pos_;
        ++pos_;
        int m = 0;
        bool digits = false;
        while (pos_ < pattern_.size() && std::isdigit(
                   static_cast<unsigned char>(pattern_[pos_]))) {
          m = m * 10 + (pattern_[pos_] - '0');
          ++pos_;
          digits = true;
        }
        int n = m;
        if (pos_ < pattern_.size() && pattern_[pos_] == ',') {
          ++pos_;
          if (pos_ < pattern_.size() &&
              std::isdigit(static_cast<unsigned char>(pattern_[pos_]))) {
            n = 0;
            while (pos_ < pattern_.size() && std::isdigit(
                       static_cast<unsigned char>(pattern_[pos_]))) {
              n = n * 10 + (pattern_[pos_] - '0');
              ++pos_;
            }
          } else {
            n = -1;
          }
        }
        if (pos_ < pattern_.size() && pattern_[pos_] == '}') {
          ++pos_;
          minCount = m;
          maxCount = n;
          quant = true;
        } else {
          pos_ = save;
        }
      }
      if (!quant) break;
      // 懒惰量词对高亮无意义，消费掉 '?' 但按贪婪匹配。
      if (pos_ < pattern_.size() && pattern_[pos_] == '?') ++pos_;
      auto rep = std::make_shared<Node>();
      rep->type = Node::Type::Repeat;
      rep->min = minCount;
      rep->max = maxCount;
      rep->kids.push_back(node);
      node = rep;
    }
    return node;
  }

  std::shared_ptr<Node> parseAtom() {
    if (pos_ >= pattern_.size()) return std::make_shared<Node>();
    const char ch = pattern_[pos_++];
    if (ch == '(') {
      bool capturing = true;
      if (pos_ < pattern_.size() && pattern_[pos_] == '?') {
        ++pos_;
        if (pos_ < pattern_.size() && pattern_[pos_] == ':') ++pos_;
        capturing = false;
      }
      const int group = capturing ? ++groupCount_ : 0;
      std::shared_ptr<Node> inner = parseAlt();
      if (pos_ >= pattern_.size() || pattern_[pos_] != ')') {
        failed_ = true;
        return inner;
      }
      ++pos_;
      if (!capturing) return inner;
      auto node = std::make_shared<Node>();
      node->type = Node::Type::Group;
      node->group = group;
      node->kids.push_back(inner);
      return node;
    }
    if (ch == '[') return parseClass();
    if (ch == '.') {
      auto node = std::make_shared<Node>();
      node->type = Node::Type::Any;
      return node;
    }
    if (ch == '^') {
      auto node = std::make_shared<Node>();
      node->type = Node::Type::Bol;
      return node;
    }
    if (ch == '$') {
      auto node = std::make_shared<Node>();
      node->type = Node::Type::Eol;
      return node;
    }
    if (ch == '\\') return parseEscape();
    auto node = std::make_shared<Node>();
    node->type = Node::Type::Char;
    node->ch = static_cast<unsigned char>(ch);
    return node;
  }

  int addClass(const CharClass& cls) {
    classes_.push_back(cls);
    return static_cast<int>(classes_.size()) - 1;
  }

  std::shared_ptr<Node> classNode(const CharClass& cls) {
    auto node = std::make_shared<Node>();
    node->type = Node::Type::Class;
    node->cls = addClass(cls);
    return node;
  }

  std::shared_ptr<Node> parseEscape() {
    if (pos_ >= pattern_.size()) {
      failed_ = true;
      return std::make_shared<Node>();
    }
    const char ch = pattern_[pos_++];
    auto assertion = [&](Node::Type type) {
      auto node = std::make_shared<Node>();
      node->type = type;
      return node;
    };
    if (ch == 'b') return assertion(Node::Type::WordB);
    if (ch == 'B') return assertion(Node::Type::NotWordB);
    CharClass cls;
    if (ch == 'd') {
      cls.ranges.push_back({static_cast<unsigned char>('0'),
                            static_cast<unsigned char>('9')});
      return classNode(cls);
    }
    if (ch == 'D') {
      cls.negate = true;
      cls.ranges.push_back({static_cast<unsigned char>('0'),
                            static_cast<unsigned char>('9')});
      return classNode(cls);
    }
    if (ch == 'w') {
      cls.ranges.push_back({static_cast<unsigned char>('a'),
                            static_cast<unsigned char>('z')});
      cls.ranges.push_back({static_cast<unsigned char>('A'),
                            static_cast<unsigned char>('Z')});
      cls.ranges.push_back({static_cast<unsigned char>('0'),
                            static_cast<unsigned char>('9')});
      cls.ranges.push_back({static_cast<unsigned char>('_'),
                            static_cast<unsigned char>('_')});
      return classNode(cls);
    }
    if (ch == 'W') {
      cls.negate = true;
      cls.ranges.push_back({static_cast<unsigned char>('a'),
                            static_cast<unsigned char>('z')});
      cls.ranges.push_back({static_cast<unsigned char>('A'),
                            static_cast<unsigned char>('Z')});
      cls.ranges.push_back({static_cast<unsigned char>('0'),
                            static_cast<unsigned char>('9')});
      cls.ranges.push_back({static_cast<unsigned char>('_'),
                            static_cast<unsigned char>('_')});
      return classNode(cls);
    }
    if (ch == 's' || ch == 'S') {
      cls.negate = (ch == 'S');
      cls.ranges.push_back({static_cast<unsigned char>(' '),
                            static_cast<unsigned char>(' ')});
      cls.ranges.push_back({static_cast<unsigned char>('\t'),
                            static_cast<unsigned char>('\t')});
      cls.ranges.push_back({static_cast<unsigned char>('\r'),
                            static_cast<unsigned char>('\r')});
      cls.ranges.push_back({static_cast<unsigned char>('\n'),
                            static_cast<unsigned char>('\n')});
      return classNode(cls);
    }
    auto node = std::make_shared<Node>();
    node->type = Node::Type::Char;
    if (ch == 'n') {
      node->ch = '\n';
    } else if (ch == 't') {
      node->ch = '\t';
    } else if (ch == 'r') {
      node->ch = '\r';
    } else {
      node->ch = static_cast<unsigned char>(ch);
    }
    return node;
  }

  std::shared_ptr<Node> parseClass() {
    CharClass cls;
    if (pos_ < pattern_.size() && pattern_[pos_] == '^') {
      cls.negate = true;
      ++pos_;
    }
    bool first = true;
    while (pos_ < pattern_.size()) {
      char ch = pattern_[pos_++];
      if (ch == ']' && !first) return classNode(cls);
      first = false;
      auto addEscape = [&](char esc) {
        if (esc == 'd') {
          cls.ranges.push_back({static_cast<unsigned char>('0'),
                                static_cast<unsigned char>('9')});
        } else if (esc == 'w') {
          cls.ranges.push_back({static_cast<unsigned char>('a'),
                                static_cast<unsigned char>('z')});
          cls.ranges.push_back({static_cast<unsigned char>('A'),
                                static_cast<unsigned char>('Z')});
          cls.ranges.push_back({static_cast<unsigned char>('0'),
                                static_cast<unsigned char>('9')});
          cls.ranges.push_back({static_cast<unsigned char>('_'),
                                static_cast<unsigned char>('_')});
        } else if (esc == 's') {
          cls.ranges.push_back({static_cast<unsigned char>(' '),
                                static_cast<unsigned char>(' ')});
          cls.ranges.push_back({static_cast<unsigned char>('\t'),
                                static_cast<unsigned char>('\t')});
          cls.ranges.push_back({'\r', '\r'});
          cls.ranges.push_back({'\n', '\n'});
        } else if (esc == 'S') {
          // 与 \s 互补，[\s\S] 才能覆盖换行和 UTF-8 的所有字节。
          auto range = [&](unsigned char lo, unsigned char hi) {
            cls.ranges.push_back({lo, hi});
          };
          range(0, '\t' - 1);
          range('\n' + 1, '\r' - 1);
          range('\r' + 1, ' ' - 1);
          range(' ' + 1, 255);
        } else {
          unsigned char c = static_cast<unsigned char>(esc);
          if (esc == 'n') c = '\n';
          if (esc == 't') c = '\t';
          if (esc == 'r') c = '\r';
          cls.ranges.push_back({c, c});
        }
      };
      if (ch == '\\' && pos_ < pattern_.size()) {
        addEscape(pattern_[pos_++]);
        continue;
      }
      unsigned char lo = static_cast<unsigned char>(ch);
      if (pos_ + 1 < pattern_.size() && pattern_[pos_] == '-') {
        char hiCh = pattern_[pos_ + 1];
        if (hiCh != ']') {
          pos_ += 2;
          cls.ranges.push_back({lo, static_cast<unsigned char>(hiCh)});
          continue;
        }
      }
      cls.ranges.push_back({lo, lo});
    }
    failed_ = true;
    return classNode(cls);
  }
};

}  // namespace ui
}  // namespace aipy
