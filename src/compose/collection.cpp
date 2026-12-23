/* SPDX-License-Identifier: MIT */
// Path expressions and collections. Written from the public UsdCollectionAPI and path
// expression documentation and checked against OpenUSD used as a black box
// (scripts/collection_openusd_conformance.py).

#include "freeusd/compose/collection.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

namespace freeusd::compose {

namespace {

using freeusd::usdc::Value;

// ---------------------------------------------------------------------------------------------
// Globs: *, ?, [abc], [a-z], [!a]

bool GlobMatch(const char* p, const char* s) {
  while (*p) {
    if (*p == '*') {
      while (*p == '*') ++p;
      if (!*p) return true;
      for (const char* t = s; *t; ++t) {
        if (GlobMatch(p, t)) return true;
      }
      return GlobMatch(p, s + std::char_traits<char>::length(s));
    }
    if (!*s) return false;
    if (*p == '?') {
      ++p;
      ++s;
      continue;
    }
    if (*p == '[') {
      const char* q = p + 1;
      bool negate = false;
      if (*q == '!' || *q == '^') {
        negate = true;
        ++q;
      }
      bool hit = false;
      bool first = true;
      while (*q && (first || *q != ']')) {
        first = false;
        if (q[1] == '-' && q[2] && q[2] != ']') {
          if (*s >= q[0] && *s <= q[2]) hit = true;
          q += 3;
        } else {
          if (*s == *q) hit = true;
          ++q;
        }
      }
      if (*q != ']') return false;  // unterminated
      if (hit == negate) return false;
      p = q + 1;
      ++s;
      continue;
    }
    if (*p != *s) return false;
    ++p;
    ++s;
  }
  return !*s;
}

bool Glob(const std::string& pattern, const std::string& s) { return GlobMatch(pattern.c_str(), s.c_str()); }

std::vector<std::string> Elements(const std::string& prim_path) {
  std::vector<std::string> out;
  std::size_t i = 1;
  while (i < prim_path.size()) {
    std::size_t j = prim_path.find('/', i);
    if (j == std::string::npos) j = prim_path.size();
    out.push_back(prim_path.substr(i, j - i));
    i = j + 1;
  }
  return out;
}

std::string Parent(const std::string& p) {
  const std::size_t s = p.rfind('/');
  return s == 0 || s == std::string::npos ? "/" : p.substr(0, s);
}

// Split "/A/B.prop" into prim path and property name.
void SplitProperty(const std::string& path, std::string* prim, std::string* prop) {
  const std::size_t slash = path.rfind('/');
  const std::size_t dot = path.find('.', slash == std::string::npos ? 0 : slash);
  if (dot == std::string::npos) {
    *prim = path;
    prop->clear();
  } else {
    *prim = path.substr(0, dot);
    *prop = path.substr(dot + 1);
  }
}

// ---------------------------------------------------------------------------------------------
// Prim facts used by predicates and by the default traversal.

int Specifier(const ComposedStage& s, const std::string& p) { return s.ResolveSpecifier(p); }

bool IsDefined(const ComposedStage& s, const std::string& p) {
  for (std::string q = p; q != "/"; q = Parent(q)) {
    if (Specifier(s, q) == 1) return false;
  }
  return true;
}

bool IsAbstract(const ComposedStage& s, const std::string& p) {
  for (std::string q = p; q != "/"; q = Parent(q)) {
    if (Specifier(s, q) == 2) return true;
  }
  return false;
}

std::string Kind(const ComposedStage& s, const std::string& p) {
  Value v;
  if (s.ResolveField(p, "kind", &v) && !v.strings.empty()) return v.strings[0];
  return std::string();
}

bool IsSubkind(const std::string& kind, const std::string& base) {
  static const std::map<std::string, std::string> parent = {
      {"model", ""}, {"group", "model"}, {"assembly", "group"}, {"component", "model"}, {"subcomponent", ""}};
  for (std::string k = kind; !k.empty();) {
    if (k == base) return true;
    auto it = parent.find(k);
    if (it == parent.end()) return false;
    k = it->second;
  }
  return false;
}

bool IsGroup(const ComposedStage& s, const std::string& p);

bool IsModel(const ComposedStage& s, const std::string& p) {
  if (p == "/") return false;
  if (!IsSubkind(Kind(s, p), "model")) return false;
  const std::string parent = Parent(p);
  return parent == "/" || IsGroup(s, parent);
}

bool IsGroup(const ComposedStage& s, const std::string& p) { return IsSubkind(Kind(s, p), "group") && IsModel(s, p); }

std::string TypeName(const ComposedStage& s, const std::string& p) {
  Value v;
  if (s.ResolveField(p, "typeName", &v) && !v.strings.empty()) return v.strings[0];
  return std::string();
}

// ---------------------------------------------------------------------------------------------
// Predicates

struct Pred {
  enum class Op { Call, Not, And, Or } op = Op::Call;
  std::string name;
  std::vector<std::string> args;
  std::vector<std::pair<std::string, std::string>> kwargs;
  std::vector<std::unique_ptr<Pred>> kids;
};

bool BoolArg(const std::string& a, bool* out) {
  if (a == "true" || a == "1") return *out = true, true;
  if (a == "false" || a == "0") return *out = false, true;
  return false;
}

const std::set<std::string>& KnownPredicates() {
  static const std::set<std::string> k = {"abstract", "defined", "model", "group", "kind",
                                          "specifier", "isa", "hasAPI", "variant"};
  return k;
}

// \p prim may be a property path: the prim predicates are false for properties.
bool EvalPred(const Pred& pr, const ComposedStage& s, const std::string& prim) {
  switch (pr.op) {
    case Pred::Op::Not: return !EvalPred(*pr.kids[0], s, prim);
    case Pred::Op::And:
      for (const auto& k : pr.kids) {
        if (!EvalPred(*k, s, prim)) return false;
      }
      return true;
    case Pred::Op::Or:
      for (const auto& k : pr.kids) {
        if (EvalPred(*k, s, prim)) return true;
      }
      return false;
    case Pred::Op::Call: break;
  }
  if (prim.find('.', prim.rfind('/')) != std::string::npos) return false;
  if (!s.GetPrim(prim)) return false;
  const std::string& n = pr.name;
  auto flag = [&](bool value) {
    bool want = true;
    if (!pr.args.empty()) BoolArg(pr.args[0], &want);
    for (const auto& [k, v] : pr.kwargs) BoolArg(v, &want);
    return value == want;
  };
  bool strict = false;
  for (const auto& [k, v] : pr.kwargs) {
    if (k == "strict") BoolArg(v, &strict);
  }
  if (n == "abstract") return flag(IsAbstract(s, prim));
  if (n == "defined") return flag(IsDefined(s, prim));
  if (n == "model") return flag(IsModel(s, prim));
  if (n == "group") return flag(IsGroup(s, prim));
  if (n == "kind") {
    const std::string kind = Kind(s, prim);
    for (const auto& a : pr.args) {
      if (strict ? kind == a : IsSubkind(kind, a)) return true;
    }
    return false;
  }
  if (n == "specifier") {
    const int sp = Specifier(s, prim);
    for (const auto& a : pr.args) {
      if ((a == "def" && sp == 0) || (a == "over" && sp == 1) || (a == "class" && sp == 2)) return true;
    }
    return false;
  }
  if (n == "isa") {
    for (const auto& a : pr.args) {
      if (strict ? TypeName(s, prim) == a : s.IsA(prim, a)) return true;
    }
    return false;
  }
  if (n == "hasAPI") {
    for (const auto& a : pr.args) {
      if (s.HasAPI(prim, a)) return true;
    }
    return false;
  }
  if (n == "variant") {
    const auto sel = s.ResolveVariantSelections(prim);
    for (const auto& [set, glob] : pr.kwargs) {
      auto it = sel.find(set);
      if (it == sel.end() || !Glob(glob, it->second)) return false;
    }
    return true;
  }
  return false;
}

// Predicate expression parser: or > and > not > primary.
struct PredParser {
  const std::string& t;
  std::size_t i = 0;
  std::string err;

  void Ws() {
    while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
  }
  bool Word(const char* w) {
    Ws();
    const std::size_t n = std::char_traits<char>::length(w);
    if (t.compare(i, n, w) == 0 && (i + n == t.size() || !(std::isalnum(static_cast<unsigned char>(t[i + n])) || t[i + n] == '_'))) {
      i += n;
      return true;
    }
    return false;
  }
  std::string Ident() {
    Ws();
    const std::size_t b = i;
    while (i < t.size() && (std::isalnum(static_cast<unsigned char>(t[i])) || t[i] == '_')) ++i;
    return t.substr(b, i - b);
  }
  // An argument value: up to ',' or ')' (or the end for the colon form).
  std::string Value(bool colon_form) {
    Ws();
    const std::size_t b = i;
    int depth = 0;
    while (i < t.size()) {
      const char c = t[i];
      if (c == '[') ++depth;
      if (c == ']') --depth;
      if (depth == 0 && (c == ',' || c == ')' || (colon_form && std::isspace(static_cast<unsigned char>(c))))) break;
      ++i;
    }
    std::string v = t.substr(b, i - b);
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
    if (v.size() >= 2 && (v[0] == '"' || v[0] == '\'') && v.back() == v[0]) v = v.substr(1, v.size() - 2);
    return v;
  }

  std::unique_ptr<Pred> Or() {
    auto a = And();
    if (!a) return nullptr;
    while (Word("or")) {
      auto b = And();
      if (!b) return nullptr;
      auto n = std::make_unique<Pred>();
      n->op = Pred::Op::Or;
      n->kids.push_back(std::move(a));
      n->kids.push_back(std::move(b));
      a = std::move(n);
    }
    return a;
  }
  std::unique_ptr<Pred> And() {
    auto a = Not();
    if (!a) return nullptr;
    for (;;) {
      const std::size_t save = i;
      if (Word("and")) {
      } else {
        // Juxtaposition means "and".
        Ws();
        if (i >= t.size() || t[i] == ')' || Word("or")) {
          i = save;
          break;
        }
      }
      auto b = Not();
      if (!b) return nullptr;
      auto n = std::make_unique<Pred>();
      n->op = Pred::Op::And;
      n->kids.push_back(std::move(a));
      n->kids.push_back(std::move(b));
      a = std::move(n);
    }
    return a;
  }
  std::unique_ptr<Pred> Not() {
    if (Word("not")) {
      auto k = Not();
      if (!k) return nullptr;
      auto n = std::make_unique<Pred>();
      n->op = Pred::Op::Not;
      n->kids.push_back(std::move(k));
      return n;
    }
    return Primary();
  }
  std::unique_ptr<Pred> Primary() {
    Ws();
    if (i < t.size() && t[i] == '(') {
      ++i;
      auto k = Or();
      Ws();
      if (!k || i >= t.size() || t[i] != ')') {
        if (err.empty()) err = "expected ')' in predicate";
        return nullptr;
      }
      ++i;
      return k;
    }
    auto p = std::make_unique<Pred>();
    p->name = Ident();
    if (p->name.empty() || !KnownPredicates().count(p->name)) {
      err = "unknown predicate '" + p->name + "'";
      return nullptr;
    }
    if (i < t.size() && t[i] == ':') {
      ++i;
      std::string v = Value(true);
      if (v.empty() || v.find('=') != std::string::npos) {
        err = "bad predicate argument";
        return nullptr;
      }
      p->args.push_back(v);
    } else if (i < t.size() && t[i] == '(') {
      ++i;
      Ws();
      if (i < t.size() && t[i] == ')') {
        ++i;
      } else {
        for (;;) {
          std::string v = Value(false);
          const std::size_t eq = v.find('=');
          if (eq != std::string::npos) {
            std::string k = v.substr(0, eq), val = v.substr(eq + 1);
            while (!k.empty() && std::isspace(static_cast<unsigned char>(k.back()))) k.pop_back();
            while (!val.empty() && std::isspace(static_cast<unsigned char>(val.front()))) val.erase(val.begin());
            p->kwargs.push_back({k, val});
          } else {
            p->args.push_back(v);
          }
          Ws();
          if (i < t.size() && t[i] == ',') {
            ++i;
            continue;
          }
          if (i < t.size() && t[i] == ')') {
            ++i;
            break;
          }
          err = "expected ')' after predicate arguments";
          return nullptr;
        }
      }
    }
    return p;
  }
};

// ---------------------------------------------------------------------------------------------
// Patterns

struct Component {
  bool descendants_before = false;  // preceded by "//"
  bool predicate_only = false;      // "{...}" with no name pattern
  std::string glob;
  std::shared_ptr<Pred> pred;
};

struct Pattern {
  bool absolute = false;
  int up = 0;  // leading ".." components of a relative pattern
  std::vector<Component> comps;
  bool trailing_descendants = false;
  bool has_property = false;
  std::string property_glob;
};

bool ParsePattern(const std::string& s, Pattern* out, std::string* err) {
  std::size_t i = 0;
  out->absolute = !s.empty() && s[0] == '/';
  bool first = true;
  for (;;) {
    if (!first && i >= s.size()) return true;
    bool desc = false;
    if (s.compare(i, 2, "//") == 0) {
      desc = true;
      i += 2;
    } else if (i < s.size() && s[i] == '/') {
      ++i;
    } else if (!first) {
      *err = "unexpected '" + s.substr(i) + "' in path pattern";
      return false;
    }
    if (i >= s.size()) {
      if (desc) out->trailing_descendants = true;
      else if (!first || !out->absolute) {
        *err = "path pattern ends with '/'";
        return false;
      }
      return true;
    }
    first = false;
    if (!out->absolute && out->comps.empty() && s.compare(i, 2, "..") == 0 &&
        (i + 2 == s.size() || s[i + 2] == '/')) {
      ++out->up;
      i += 2;
      if (i >= s.size()) return true;
      continue;
    }
    Component c;
    c.descendants_before = desc;
    const std::size_t b = i;
    int bracket = 0;
    while (i < s.size()) {
      const char ch = s[i];
      if (ch == '[') ++bracket;
      else if (ch == ']') --bracket;
      else if (bracket == 0 && (ch == '/' || ch == '.' || ch == '{')) break;
      ++i;
    }
    c.glob = s.substr(b, i - b);
    if (i < s.size() && s[i] == '{') {
      int depth = 0;
      const std::size_t pb = i;
      for (; i < s.size(); ++i) {
        if (s[i] == '{') ++depth;
        if (s[i] == '}' && --depth == 0) break;
      }
      if (i >= s.size()) {
        *err = "unterminated predicate";
        return false;
      }
      const std::string body = s.substr(pb + 1, i - pb - 1);
      ++i;
      PredParser pp{body};
      auto pred = pp.Or();
      pp.Ws();
      if (!pred || pp.i != body.size()) {
        *err = pp.err.empty() ? "bad predicate '" + body + "'" : pp.err;
        return false;
      }
      c.pred = std::move(pred);
      if (c.glob.empty()) {
        c.glob = "*";
        c.predicate_only = true;
      }
    }
    if (c.glob.empty()) {
      *err = "empty path component";
      return false;
    }
    out->comps.push_back(std::move(c));
    if (i < s.size() && s[i] == '.') {
      out->has_property = true;
      out->property_glob = s.substr(i + 1);
      if (out->property_glob.empty() || out->property_glob.find('/') != std::string::npos) {
        *err = "bad property pattern";
        return false;
      }
      return true;
    }
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Expression tree

struct PathExpression::Node {
  enum class Op { Pattern, Ref, Complement, Union, Intersect, Difference } op = Op::Pattern;
  Pattern pattern;
  std::string ref_prim, ref_name;  // %<prim>:<name>; empty prim means "%:name" or "%_"
  std::vector<std::unique_ptr<Node>> kids;
};

namespace {

using Node = PathExpression::Node;

struct Token {
  enum class Kind { Path, Op, End } kind = Kind::End;
  std::string text;
};

bool Tokenize(const std::string& t, std::vector<Token>* out, std::string* err) {
  std::size_t i = 0;
  while (i < t.size()) {
    const char c = t[i];
    if (std::isspace(static_cast<unsigned char>(c))) {
      ++i;
      continue;
    }
    if (c == '~' || c == '+' || c == '&' || c == '-' || c == '(' || c == ')') {
      out->push_back({Token::Kind::Op, std::string(1, c)});
      ++i;
      continue;
    }
    const std::size_t b = i;
    int bracket = 0, brace = 0;
    while (i < t.size()) {
      const char d = t[i];
      if (d == '[') ++bracket;
      else if (d == ']') --bracket;
      else if (d == '{') ++brace;
      else if (d == '}') --brace;
      else if (bracket == 0 && brace == 0 &&
               (std::isspace(static_cast<unsigned char>(d)) || d == '~' || d == '+' || d == '&' || d == '-' ||
                d == '(' || d == ')'))
        break;
      ++i;
    }
    if (bracket != 0 || brace != 0) {
      *err = "unbalanced brackets in '" + t.substr(b) + "'";
      return false;
    }
    out->push_back({Token::Kind::Path, t.substr(b, i - b)});
  }
  out->push_back({Token::Kind::End, ""});
  return true;
}

struct ExprParser {
  std::vector<Token> toks;
  std::size_t i = 0;
  std::string err;

  bool IsOp(const char* o) const { return toks[i].kind == Token::Kind::Op && toks[i].text == o; }
  bool StartsUnary() const {
    return toks[i].kind == Token::Kind::Path || IsOp("~") || IsOp("(");
  }
  static std::unique_ptr<Node> Bin(Node::Op op, std::unique_ptr<Node> a, std::unique_ptr<Node> b) {
    auto n = std::make_unique<Node>();
    n->op = op;
    n->kids.push_back(std::move(a));
    n->kids.push_back(std::move(b));
    return n;
  }
  // Loosest to tightest: difference, intersection, union, implied union, complement.
  std::unique_ptr<Node> Difference() {
    auto a = Intersect();
    while (a && IsOp("-")) {
      ++i;
      auto b = Intersect();
      if (!b) return nullptr;
      a = Bin(Node::Op::Difference, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<Node> Intersect() {
    auto a = Union();
    while (a && IsOp("&")) {
      ++i;
      auto b = Union();
      if (!b) return nullptr;
      a = Bin(Node::Op::Intersect, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<Node> Union() {
    auto a = Implied();
    while (a && IsOp("+")) {
      ++i;
      auto b = Implied();
      if (!b) return nullptr;
      a = Bin(Node::Op::Union, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<Node> Implied() {
    auto a = Unary();
    while (a && StartsUnary()) {
      auto b = Unary();
      if (!b) return nullptr;
      a = Bin(Node::Op::Union, std::move(a), std::move(b));
    }
    return a;
  }
  std::unique_ptr<Node> Unary() {
    if (IsOp("~")) {
      ++i;
      if (IsOp("~")) {
        err = "expected path expression after '~'";
        return nullptr;
      }
      auto k = Unary();
      if (!k) return nullptr;
      auto n = std::make_unique<Node>();
      n->op = Node::Op::Complement;
      n->kids.push_back(std::move(k));
      return n;
    }
    if (IsOp("(")) {
      ++i;
      auto k = Difference();
      if (!k) return nullptr;
      if (!IsOp(")")) {
        err = "expected ')'";
        return nullptr;
      }
      ++i;
      return k;
    }
    if (toks[i].kind != Token::Kind::Path) {
      err = toks[i].kind == Token::Kind::End ? "unexpected end of expression" : "unexpected '" + toks[i].text + "'";
      return nullptr;
    }
    const std::string text = toks[i++].text;
    auto n = std::make_unique<Node>();
    if (text[0] == '%') {
      n->op = Node::Op::Ref;
      if (text != "%_") {
        const std::size_t colon = text.rfind(':');
        if (colon == std::string::npos || colon + 1 == text.size()) {
          err = "bad expression reference '" + text + "'";
          return nullptr;
        }
        n->ref_prim = text.substr(1, colon - 1);
        n->ref_name = text.substr(colon + 1);
      }
      return n;
    }
    if (!ParsePattern(text, &n->pattern, &err)) return nullptr;
    return n;
  }
};

// Depth guard for collections that reference each other.
thread_local int g_collection_depth = 0;

}  // namespace

PathExpression::PathExpression() = default;
PathExpression::~PathExpression() = default;
PathExpression::PathExpression(PathExpression&&) noexcept = default;
PathExpression& PathExpression::operator=(PathExpression&&) noexcept = default;

bool PathExpression::Parse(const std::string& text, PathExpression* out, std::string* err) {
  out->root_.reset();
  ExprParser p;
  std::string e;
  if (!Tokenize(text, &p.toks, &e)) {
    if (err) *err = e;
    return false;
  }
  if (p.toks.size() == 1) return true;  // empty expression
  auto root = p.Difference();
  if (root && p.toks[p.i].kind != Token::Kind::End) {
    p.err = "unexpected '" + p.toks[p.i].text + "'";
    root.reset();
  }
  if (!root) {
    if (err) *err = p.err.empty() ? "bad path expression" : p.err;
    return false;
  }
  out->root_ = std::move(root);
  return true;
}

bool PathExpression::Empty() const noexcept { return !root_; }

namespace {

bool MatchPattern(const Pattern& pat, const ComposedStage& stage, const std::string& path, const std::string& anchor) {
  std::string prim, prop;
  SplitProperty(path, &prim, &prop);
  if (prim == "/" || prim.empty()) return false;
  const std::vector<std::string> elems = Elements(prim);
  // Anchor relative patterns: literal leading components.
  std::vector<std::string> prefix;
  if (!pat.absolute) {
    prefix = Elements(anchor == "/" ? std::string() : anchor);
    for (int k = 0; k < pat.up; ++k) {
      if (prefix.empty()) return false;
      prefix.pop_back();
    }
  }
  if (elems.size() < prefix.size()) return false;
  for (std::size_t k = 0; k < prefix.size(); ++k) {
    if (elems[k] != prefix[k]) return false;
  }
  std::function<bool(std::size_t, std::size_t, bool)> rec = [&](std::size_t ci, std::size_t ei, bool prefix_only) {
    if (ci == pat.comps.size()) return prefix_only || ei == elems.size();
    const Component& c = pat.comps[ci];
    auto here = [&](std::size_t k) {
      if (!Glob(c.glob, elems[k])) return false;
      if (c.pred) {
        std::string p;
        for (std::size_t j = 0; j <= k; ++j) p += "/" + elems[j];
        if (!EvalPred(*c.pred, stage, p)) return false;
      }
      return true;
    };
    if (c.descendants_before) {
      for (std::size_t k = ei; k < elems.size(); ++k) {
        if (here(k) && rec(ci + 1, k + 1, prefix_only)) return true;
      }
      return false;
    }
    return ei < elems.size() && here(ei) && rec(ci + 1, ei + 1, prefix_only);
  };
  const std::size_t start = prefix.size();
  if (pat.trailing_descendants) return rec(0, start, true);
  // "//{predicate}" at the end selects objects at or below the prefix, properties included;
  // for a property the predicate is evaluated on the property itself.
  if (!prop.empty() && !pat.has_property && !pat.comps.empty() && pat.comps.back().descendants_before &&
      pat.comps.back().predicate_only) {
    if (!EvalPred(*pat.comps.back().pred, stage, path)) return false;
    std::function<bool(std::size_t, std::size_t)> head = [&](std::size_t ci, std::size_t ei) {
      if (ci + 1 == pat.comps.size()) return true;  // the "//" absorbs the rest
      const Component& c = pat.comps[ci];
      auto here = [&](std::size_t k) {
        if (!Glob(c.glob, elems[k])) return false;
        if (!c.pred) return true;
        std::string p;
        for (std::size_t j = 0; j <= k; ++j) p += "/" + elems[j];
        return EvalPred(*c.pred, stage, p);
      };
      if (c.descendants_before) {
        for (std::size_t k = ei; k < elems.size(); ++k) {
          if (here(k) && head(ci + 1, k + 1)) return true;
        }
        return false;
      }
      return ei < elems.size() && here(ei) && head(ci + 1, ei + 1);
    };
    return head(0, start);
  }
  if (prop.empty() != !pat.has_property) return false;
  if (pat.has_property && !Glob(pat.property_glob, prop)) return false;
  return rec(0, start, false);
}

bool ReferencedExpressionMatch(const ComposedStage& stage, const std::string& collection_path, const std::string& path);

bool Eval(const Node& n, const ComposedStage& stage, const std::string& path, const std::string& anchor) {
  switch (n.op) {
    case Node::Op::Pattern: return MatchPattern(n.pattern, stage, path, anchor);
    case Node::Op::Ref: {
      if (n.ref_prim.empty()) return false;
      std::string prim = n.ref_prim;
      if (prim[0] != '/') prim = (anchor == "/" ? "" : anchor) + "/" + prim;
      return ReferencedExpressionMatch(stage, prim + ".collection:" + n.ref_name, path);
    }
    case Node::Op::Complement: return !Eval(*n.kids[0], stage, path, anchor);
    case Node::Op::Union: return Eval(*n.kids[0], stage, path, anchor) || Eval(*n.kids[1], stage, path, anchor);
    case Node::Op::Intersect: return Eval(*n.kids[0], stage, path, anchor) && Eval(*n.kids[1], stage, path, anchor);
    case Node::Op::Difference: return Eval(*n.kids[0], stage, path, anchor) && !Eval(*n.kids[1], stage, path, anchor);
  }
  return false;
}

// Prims OpenUSD's default traversal visits (active, defined, not abstract; nothing below an
// instance; no prototypes), depth first.
std::vector<std::string> TraversedPrims(const ComposedStage& stage) {
  std::vector<std::string> out;
  std::unordered_map<std::string, bool> ok;
  ok["/"] = true;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || !p.prototype_source.empty()) continue;
    auto it = ok.find(Parent(p.path));
    const bool parent_ok = it != ok.end() && it->second;
    const int spec = stage.ResolveSpecifier(p.path);
    const bool good = parent_ok && p.active && spec == 0;
    ok[p.path] = good;
    if (good) out.push_back(p.path);
  }
  return out;
}

struct Collection {
  std::string prim, name;
  std::string rule = "expandPrims";
  bool include_root = false;
  std::vector<std::string> includes, excludes;
  std::string expression;
};

bool ReadCollection(const ComposedStage& stage, const std::string& collection_path, Collection* c, std::string* err) {
  const std::string marker = ".collection:";
  const std::size_t at = collection_path.find(marker);
  if (at == std::string::npos) {
    if (err) *err = "not a collection path: " + collection_path;
    return false;
  }
  c->prim = collection_path.substr(0, at);
  c->name = collection_path.substr(at + marker.size());
  if (!stage.GetPrim(c->prim)) {
    if (err) *err = "no prim at " + c->prim;
    return false;
  }
  const std::string base = c->prim + ".collection:" + c->name + ":";
  Value v;
  if (stage.ResolveDefault(base + "expansionRule", &v) && !v.strings.empty()) c->rule = v.strings[0];
  // The fallback counts too: LightAPI's lightLink and shadowLink collections include the root.
  if (stage.ResolveAtTimeOrFallback(base + "includeRoot", 0, &v) && !v.ints.empty()) c->include_root = v.ints[0] != 0;
  if (stage.ResolveDefault(base + "membershipExpression", &v) && !v.strings.empty()) c->expression = v.strings[0];
  c->includes = stage.ResolveTargets(base + "includes", "targetPaths");
  c->excludes = stage.ResolveTargets(base + "excludes", "targetPaths");
  return true;
}

bool RuleMode(const Collection& c) { return !c.includes.empty() || !c.excludes.empty() || c.include_root; }

// Rule map for an includes/excludes collection: path -> the expansion rule of the collection
// that included it, or "exclude". Included collections merge in with their own rules; later
// entries win, and the collection's own excludes win over everything.
using Rules = std::map<std::string, std::string>;

void BuildRules(const ComposedStage& stage, const Collection& c, Rules* rules, std::set<std::string>* seen) {
  if (!seen->insert(c.prim + ".collection:" + c.name).second) return;
  for (const auto& inc : c.includes) {
    if (inc.find(".collection:") != std::string::npos) {
      Collection other;
      if (!ReadCollection(stage, inc, &other, nullptr)) continue;
      if (RuleMode(other)) {
        Rules sub;
        BuildRules(stage, other, &sub, seen);
        for (const auto& [p, r] : sub) (*rules)[p] = r;
      }
      // Including an expression-based collection contributes nothing (OpenUSD behavior).
      continue;
    }
    (*rules)[inc] = c.rule;
  }
  if (c.include_root) (*rules)["/"] = c.rule;
  for (const auto& exc : c.excludes) (*rules)[exc] = "exclude";
}

bool RuleMember(const Rules& rules, const std::string& path) {
  auto exact = rules.find(path);
  if (exact != rules.end()) return exact->second != "exclude";
  std::string prim, prop;
  SplitProperty(path, &prim, &prop);
  if (prop.empty()) {
    if (prim == "/") return false;
    prim = Parent(prim);
  }
  for (std::string q = prim;; q = Parent(q)) {
    auto it = rules.find(q);
    if (it != rules.end()) {
      if (it->second == "expandPrimsAndProperties") return true;
      if (it->second == "expandPrims") return prop.empty();
      return false;  // exclude, explicitOnly
    }
    if (q == "/") return false;
  }
}

bool MemberOf(const ComposedStage& stage, const Collection& c, const std::string& path) {
  if (g_collection_depth > 32) return false;
  ++g_collection_depth;
  bool result = false;
  if (RuleMode(c)) {
    Rules rules;
    std::set<std::string> seen;
    BuildRules(stage, c, &rules, &seen);
    result = RuleMember(rules, path);
  } else if (!c.expression.empty()) {
    PathExpression e;
    std::string prim, prop;
    SplitProperty(path, &prim, &prop);
    const bool props_ok = c.rule == "expandPrimsAndProperties";
    if ((prop.empty() || props_ok) && PathExpression::Parse(c.expression, &e, nullptr)) result = e.Match(stage, path, c.prim);
  }
  --g_collection_depth;
  return result;
}

// A "%/Prim:name" reference stands for that collection's membership expression; collections
// that use includes/excludes contribute nothing through a reference.
bool ReferencedExpressionMatch(const ComposedStage& stage, const std::string& collection_path, const std::string& path) {
  Collection c;
  if (g_collection_depth > 32 || !ReadCollection(stage, collection_path, &c, nullptr) || c.expression.empty()) return false;
  PathExpression e;
  if (!PathExpression::Parse(c.expression, &e, nullptr)) return false;
  ++g_collection_depth;
  const bool r = e.Match(stage, path, c.prim);
  --g_collection_depth;
  return r;
}

}  // namespace

bool PathExpression::Match(const ComposedStage& stage, const std::string& path, const std::string& anchor) const {
  return root_ && Eval(*root_, stage, path, anchor);
}

std::vector<std::string> MatchPathExpression(const ComposedStage& stage, const std::string& expression,
                                             const std::string& anchor, bool include_properties, std::string* err) {
  std::vector<std::string> out;
  PathExpression e;
  if (!PathExpression::Parse(expression, &e, err)) return out;
  for (const auto& p : TraversedPrims(stage)) {
    if (e.Match(stage, p, anchor)) out.push_back(p);
    if (!include_properties) continue;
    for (const auto& name : stage.PropertyNames(p)) {
      const std::string pp = p + "." + name;
      if (e.Match(stage, pp, anchor)) out.push_back(pp);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::vector<std::string> ComputeCollectionIncludedPaths(const ComposedStage& stage, const std::string& collection_path,
                                                        std::string* err) {
  std::vector<std::string> out;
  Collection c;
  if (!ReadCollection(stage, collection_path, &c, err)) return out;
  if (!RuleMode(c) && !c.expression.empty()) {
    PathExpression probe;
    if (!PathExpression::Parse(c.expression, &probe, err)) return out;
  }
  // Rule-based collections can include properties through any rule (included collections keep
  // their own expansion rules); properties named directly count even when the prim lacks them.
  const bool rule_mode = RuleMode(c);
  const bool props = rule_mode || c.rule == "expandPrimsAndProperties";
  std::set<std::string> listed;
  if (rule_mode) {
    Rules rules;
    std::set<std::string> seen;
    BuildRules(stage, c, &rules, &seen);
    for (const auto& [p, r] : rules) {
      if (r != "exclude" && p.find('.') != std::string::npos) listed.insert(p);
    }
  }
  for (const auto& p : TraversedPrims(stage)) {
    if (MemberOf(stage, c, p)) out.push_back(p);
    std::set<std::string> names;
    for (const auto& name : stage.PropertyNames(p)) names.insert(p + "." + name);
    // Listed properties count even when the prim has no such property.
    for (auto it = listed.lower_bound(p + "."); it != listed.end() && it->compare(0, p.size() + 1, p + ".") == 0; ++it)
      names.insert(*it);
    for (const auto& pp : names) {
      if ((props || listed.count(pp)) && MemberOf(stage, c, pp)) out.push_back(pp);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool CollectionIncludesPath(const ComposedStage& stage, const std::string& collection_path, const std::string& path,
                            std::string* err) {
  Collection c;
  if (!ReadCollection(stage, collection_path, &c, err)) return false;
  return MemberOf(stage, c, path);
}

}  // namespace freeusd::compose
