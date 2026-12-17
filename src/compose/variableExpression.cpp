/* SPDX-License-Identifier: MIT */
#include "freeusd/compose/variableExpression.hpp"

#include <algorithm>
#include <cctype>
#include <memory>
#include <regex>
#include <set>
#include <sstream>

#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/value.hpp"

namespace freeusd::compose {

// ---- values -------------------------------------------------------------------------------------

ExprValue ExprValue::Bool(bool v) {
  ExprValue r;
  r.kind = Kind::Bool;
  r.b = v;
  return r;
}

ExprValue ExprValue::Int(std::int64_t v) {
  ExprValue r;
  r.kind = Kind::Int;
  r.i = v;
  return r;
}

ExprValue ExprValue::String(std::string v) {
  ExprValue r;
  r.kind = Kind::String;
  r.s = std::move(v);
  return r;
}

bool ExprValue::operator==(const ExprValue& o) const {
  if (kind != o.kind) return false;
  switch (kind) {
    case Kind::None:
    case Kind::EmptyList:
      return true;
    case Kind::Bool:
      return b == o.b;
    case Kind::Int:
      return i == o.i;
    case Kind::String:
      return s == o.s;
    case Kind::BoolList:
      return bools == o.bools;
    case Kind::IntList:
      return ints == o.ints;
    case Kind::StringList:
      return strings == o.strings;
  }
  return false;
}

namespace {

std::string JsonString(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\t': o += "\\t"; break;
      case '\r': o += "\\r"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          o += buf;
        } else {
          o += static_cast<char>(c);
        }
    }
  }
  return o + "\"";
}

const char* KindName(ExprValue::Kind k) {
  switch (k) {
    case ExprValue::Kind::None: return "None";
    case ExprValue::Kind::Bool: return "bool";
    case ExprValue::Kind::Int: return "int";
    case ExprValue::Kind::String: return "string";
    case ExprValue::Kind::BoolList:
    case ExprValue::Kind::IntList:
    case ExprValue::Kind::StringList:
    case ExprValue::Kind::EmptyList: return "list";
  }
  return "?";
}

bool IsList(const ExprValue& v) {
  return v.kind == ExprValue::Kind::BoolList || v.kind == ExprValue::Kind::IntList ||
         v.kind == ExprValue::Kind::StringList || v.kind == ExprValue::Kind::EmptyList;
}

std::size_t ListSize(const ExprValue& v) {
  switch (v.kind) {
    case ExprValue::Kind::BoolList: return v.bools.size();
    case ExprValue::Kind::IntList: return v.ints.size();
    case ExprValue::Kind::StringList: return v.strings.size();
    default: return 0;
  }
}

}  // namespace

std::string ExprValue::ToJson() const {
  switch (kind) {
    case Kind::None: return "null";
    case Kind::Bool: return b ? "true" : "false";
    case Kind::Int: return std::to_string(i);
    case Kind::String: return JsonString(s);
    case Kind::EmptyList: return "[]";
    case Kind::BoolList: {
      std::string o = "[";
      for (std::size_t k = 0; k < bools.size(); ++k) o += (k ? "," : "") + std::string(bools[k] ? "true" : "false");
      return o + "]";
    }
    case Kind::IntList: {
      std::string o = "[";
      for (std::size_t k = 0; k < ints.size(); ++k) o += (k ? "," : "") + std::to_string(ints[k]);
      return o + "]";
    }
    case Kind::StringList: {
      std::string o = "[";
      for (std::size_t k = 0; k < strings.size(); ++k) o += (k ? "," : "") + JsonString(strings[k]);
      return o + "]";
    }
  }
  return "null";
}

// ---- syntax tree ----------------------------------------------------------------------------

namespace {

struct Node {
  enum class Type { Literal, Var, Str, List, Call } type = Type::Literal;
  ExprValue literal;                       // Literal
  std::string name;                        // Var, Call
  bool has_fallback = false;               // Var
  ExprValue fallback;                      // Var
  std::string fallback_error;              // Var: fallback list with mixed types
  // Str: alternating text pieces and variable references.
  std::vector<std::string> pieces;         // text before each var, plus trailing text
  std::vector<std::shared_ptr<Node>> vars; // Str vars, List elements, Call arguments
  std::size_t pos = 0;
};
using NodePtr = std::shared_ptr<Node>;

class Parser {
 public:
  explicit Parser(const std::string& s) : s_(s) {}

  NodePtr ParseExpression(std::string* err) {
    if (s_.empty() || s_[0] != '`') return Fail("Expressions must begin with '`'", 0, err);
    i_ = 1;
    NodePtr n = Term(err);
    if (!n) return nullptr;
    if (i_ >= s_.size() || s_[i_] != '`') return Fail("Missing ending '`'", i_, err);
    if (i_ + 1 != s_.size()) return Fail("Unexpected text after expression", i_ + 1, err);
    return n;
  }

 private:
  const std::string& s_;
  std::size_t i_ = 0;

  NodePtr Fail(const std::string& what, std::size_t at, std::string* err) {
    if (err && err->empty()) *err = what + " at character " + std::to_string(at);
    return nullptr;
  }

  void Spaces() {
    while (i_ < s_.size() && s_[i_] == ' ') ++i_;
  }

  static bool IdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
  static bool IdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

  bool Word(const char* w) {
    const std::size_t n = std::char_traits<char>::length(w);
    if (s_.compare(i_, n, w) != 0) return false;
    if (i_ + n < s_.size() && IdentChar(s_[i_ + n])) return false;
    i_ += n;
    return true;
  }

  // Literal value (int, bool, None, string without substitutions, list of literals).
  bool Literal(ExprValue* out, bool allow_none, bool allow_list, std::string* err) {
    const std::size_t start = i_;
    if (i_ < s_.size() && (s_[i_] == '"' || s_[i_] == '\'')) {
      NodePtr str = String(err, /*substitute=*/false);
      if (!str) return false;
      *out = ExprValue::String(str->pieces.empty() ? std::string() : str->pieces[0]);
      return true;
    }
    if (i_ < s_.size() && (s_[i_] == '-' || std::isdigit(static_cast<unsigned char>(s_[i_])))) {
      std::size_t j = i_ + (s_[i_] == '-' ? 1 : 0);
      const std::size_t digits = j;
      while (j < s_.size() && std::isdigit(static_cast<unsigned char>(s_[j]))) ++j;
      if (j == digits) {
        Fail("Unexpected expression", start, err);
        return false;
      }
      const std::string text = s_.substr(i_, j - i_);
      errno = 0;
      char* end = nullptr;
      const long long v = std::strtoll(text.c_str(), &end, 10);
      if (errno == ERANGE) {
        Fail("Integer " + text + " out of range.", start, err);
        return false;
      }
      i_ = j;
      *out = ExprValue::Int(v);
      return true;
    }
    if (Word("true") || Word("True")) {
      *out = ExprValue::Bool(true);
      return true;
    }
    if (Word("false") || Word("False")) {
      *out = ExprValue::Bool(false);
      return true;
    }
    if (allow_none && (Word("None") || Word("none"))) {
      *out = ExprValue();
      return true;
    }
    if (allow_list && i_ < s_.size() && s_[i_] == '[') {
      NodePtr list = List(err, /*literals_only=*/true);
      if (!list) return false;
      std::vector<ExprValue> items;
      for (const auto& e : list->vars) items.push_back(e->literal);
      std::string lerr;
      if (!MakeList(items, out, &lerr)) {
        if (err && err->empty()) *err = lerr;
        return false;
      }
      return true;
    }
    Fail("Unexpected expression", start, err);
    return false;
  }

 public:
  static bool MakeList(const std::vector<ExprValue>& items, ExprValue* out, std::string* err) {
    if (items.empty()) {
      out->kind = ExprValue::Kind::EmptyList;
      return true;
    }
    const ExprValue::Kind k = items[0].kind;
    for (std::size_t n = 0; n < items.size(); ++n) {
      const auto& it = items[n];
      if (it.kind == ExprValue::Kind::None || IsList(it) || it.kind != k) {
        *err = std::string("Unexpected value of type ") + KindName(it.kind) + " in list at element " + std::to_string(n);
        return false;
      }
    }
    ExprValue v;
    if (k == ExprValue::Kind::Bool) {
      v.kind = ExprValue::Kind::BoolList;
      for (const auto& it : items) v.bools.push_back(it.b);
    } else if (k == ExprValue::Kind::Int) {
      v.kind = ExprValue::Kind::IntList;
      for (const auto& it : items) v.ints.push_back(it.i);
    } else {
      v.kind = ExprValue::Kind::StringList;
      for (const auto& it : items) v.strings.push_back(it.s);
    }
    *out = std::move(v);
    return true;
  }

 private:
  // "${NAME}" or "${NAME:fallback}" starting at i_ (which points at '$').
  NodePtr Variable(std::string* err) {
    auto n = std::make_shared<Node>();
    n->type = Node::Type::Var;
    n->pos = i_;
    i_ += 2;  // "${"
    if (i_ >= s_.size() || !IdentStart(s_[i_])) return Fail("Variables must be a C identifier", i_, err);
    const std::size_t b = i_;
    while (i_ < s_.size() && IdentChar(s_[i_])) ++i_;
    n->name = s_.substr(b, i_ - b);
    if (i_ < s_.size() && s_[i_] == ':') {
      ++i_;
      const std::size_t at = i_;
      std::string lerr;
      if (!Literal(&n->fallback, /*allow_none=*/false, /*allow_list=*/true, &lerr)) {
        if (lerr.rfind("Unexpected value of type", 0) != 0) return Fail("Expected a fallback value after ':'", at, err);
        // A badly typed list fallback is an error only when the fallback is used.
        n->fallback_error = lerr;
      }
      n->has_fallback = true;
    }
    if (i_ >= s_.size() || s_[i_] != '}') return Fail("Missing ending '}'", i_, err);
    ++i_;
    return n;
  }

  static bool Escape(const std::string& s, std::size_t* i, std::string* out) {
    // *i points just after the backslash.
    if (*i >= s.size()) return false;
    const char c = s[(*i)++];
    switch (c) {
      case 'n': *out += '\n'; return true;
      case 't': *out += '\t'; return true;
      case 'r': *out += '\r'; return true;
      case 'a': *out += '\a'; return true;
      case 'b': *out += '\b'; return true;
      case 'f': *out += '\f'; return true;
      case 'v': *out += '\v'; return true;
      case 'x': {
        int v = 0;
        int n = 0;
        while (n < 2 && *i < s.size() && std::isxdigit(static_cast<unsigned char>(s[*i]))) {
          const char h = s[(*i)++];
          v = v * 16 + (std::isdigit(static_cast<unsigned char>(h)) ? h - '0' : (std::tolower(h) - 'a' + 10));
          ++n;
        }
        *out += static_cast<char>(v);
        return true;
      }
      default:
        if (c >= '0' && c <= '7') {
          int v = c - '0';
          int n = 1;
          while (n < 3 && *i < s.size() && s[*i] >= '0' && s[*i] <= '7') {
            v = v * 8 + (s[(*i)++] - '0');
            ++n;
          }
          *out += static_cast<char>(v);
          return true;
        }
        *out += c;
        return true;
    }
  }

  NodePtr String(std::string* err, bool substitute) {
    auto n = std::make_shared<Node>();
    n->type = Node::Type::Str;
    n->pos = i_;
    const char q = s_[i_++];
    std::string cur;
    for (;;) {
      if (i_ >= s_.size()) return Fail(std::string("Missing ending '") + q + "'", i_, err);
      const char c = s_[i_];
      if (c == q) {
        ++i_;
        break;
      }
      if (c == '\\') {
        ++i_;
        if (i_ < s_.size() && s_[i_] == '$') {
          cur += '$';
          ++i_;
          continue;
        }
        if (!Escape(s_, &i_, &cur)) return Fail(std::string("Missing ending '") + q + "'", i_, err);
        continue;
      }
      if (substitute && c == '$' && i_ + 1 < s_.size() && s_[i_ + 1] == '{') {
        NodePtr v = Variable(err);
        if (!v) return nullptr;
        n->pieces.push_back(cur);
        cur.clear();
        n->vars.push_back(v);
        continue;
      }
      cur += c;
      ++i_;
    }
    n->pieces.push_back(cur);
    return n;
  }

  NodePtr List(std::string* err, bool literals_only) {
    auto n = std::make_shared<Node>();
    n->type = Node::Type::List;
    n->pos = i_;
    ++i_;  // '['
    const std::size_t save = i_;
    Spaces();
    if (i_ < s_.size() && s_[i_] == ']') {
      ++i_;
      return n;
    }
    i_ = save;
    for (;;) {
      NodePtr e;
      if (literals_only) {
        e = std::make_shared<Node>();
        if (!Literal(&e->literal, /*allow_none=*/true, /*allow_list=*/false, err)) {
          return Fail("Missing ending ']'", i_, err);
        }
      } else {
        e = ListElement(err);
        if (!e) return nullptr;
      }
      n->vars.push_back(e);
      const std::size_t after = i_;
      Spaces();
      if (i_ < s_.size() && s_[i_] == ',') {
        ++i_;
        Spaces();
        continue;
      }
      i_ = after;
      if (i_ < s_.size() && s_[i_] == ']') {
        ++i_;
        return n;
      }
      return Fail("Missing ending ']'", i_, err);
    }
  }

  // List element: a literal (no nested lists) or a variable.
  NodePtr ListElement(std::string* err) {
    if (i_ + 1 < s_.size() && s_[i_] == '$' && s_[i_ + 1] == '{') return Variable(err);
    auto e = std::make_shared<Node>();
    e->pos = i_;
    std::string lerr;
    if (i_ < s_.size() && (s_[i_] == '"' || s_[i_] == '\'')) {
      NodePtr str = String(err, /*substitute=*/true);
      return str;
    }
    if (!Literal(&e->literal, /*allow_none=*/true, /*allow_list=*/false, &lerr)) {
      return Fail("Missing ending ']'", i_, err);
    }
    return e;
  }

  NodePtr Term(std::string* err) {
    if (i_ >= s_.size()) return Fail("Unexpected expression", i_, err);
    const char c = s_[i_];
    if (c == '$' && i_ + 1 < s_.size() && s_[i_ + 1] == '{') return Variable(err);
    if (c == '"' || c == '\'') return String(err, /*substitute=*/true);
    if (c == '[') return List(err, /*literals_only=*/false);
    if (IdentStart(c)) {
      const std::size_t b = i_;
      std::size_t j = i_;
      while (j < s_.size() && IdentChar(s_[j])) ++j;
      const std::string word = s_.substr(b, j - b);
      std::size_t k = j;
      while (k < s_.size() && s_[k] == ' ') ++k;
      if (k < s_.size() && s_[k] == '(') {
        static const std::set<std::string> kFunctions = {"defined", "if",  "and", "or",  "not",      "eq",
                                                         "neq",     "lt",  "leq", "gt",  "geq",      "contains",
                                                         "matches_regex", "at", "len"};
        if (!kFunctions.count(word)) return Fail("Unknown function " + word, b, err);
        auto n = std::make_shared<Node>();
        n->type = Node::Type::Call;
        n->name = word;
        n->pos = b;
        i_ = k + 1;
        Spaces();
        if (i_ < s_.size() && s_[i_] == ')') {
          ++i_;
        } else {
          for (;;) {
            NodePtr a = Term(err);
            if (!a) return nullptr;
            n->vars.push_back(a);
            Spaces();
            if (i_ < s_.size() && s_[i_] == ',') {
              ++i_;
              Spaces();
              continue;
            }
            if (i_ < s_.size() && s_[i_] == ')') {
              ++i_;
              break;
            }
            return Fail("Missing ending ')'", i_, err);
          }
        }
        std::string aerr;
        if (!CheckArity(n->name, n->vars.size(), &aerr)) return Fail(aerr, b, err);
        return n;
      }
    }
    auto n = std::make_shared<Node>();
    n->pos = i_;
    std::string lerr;
    if (!Literal(&n->literal, /*allow_none=*/true, /*allow_list=*/false, &lerr)) {
      return Fail("Unexpected expression", n->pos, err);
    }
    return n;
  }

  static bool CheckArity(const std::string& f, std::size_t n, std::string* err) {
    std::size_t lo = 2;
    std::size_t hi = 2;
    if (f == "defined") {
      lo = 1;
      hi = SIZE_MAX;
    } else if (f == "and" || f == "or") {
      lo = 2;
      hi = SIZE_MAX;
    } else if (f == "if") {
      lo = 2;
      hi = 3;
    } else if (f == "not" || f == "len") {
      lo = hi = 1;
    }
    if (n >= lo && n <= hi) return true;
    if (hi == SIZE_MAX) {
      *err = "Function '" + f + "' requires at least " + std::to_string(lo) + " arguments.";
    } else {
      *err = "Function '" + f + "' does not take " + std::to_string(n) + " arguments.";
    }
    return false;
  }
};

// ---- evaluation -------------------------------------------------------------------------------

class Evaluator {
 public:
  Evaluator(const ExprVariables& vars, ExprResult* result) : vars_(vars), result_(result) {}

  // Returns false (with an error recorded) on failure.
  bool Eval(const Node& n, ExprValue* out) {
    switch (n.type) {
      case Node::Type::Literal:
        *out = n.literal;
        return true;
      case Node::Type::Var:
        return Var(n, out);
      case Node::Type::Str: {
        std::string s = n.pieces[0];
        for (std::size_t k = 0; k < n.vars.size(); ++k) {
          ExprValue v;
          const Node& var = *n.vars[k];
          if (!vars_.count(var.name) && !var.has_fallback) {
            // An undefined variable inside a string is left as written.
            Use(var.name);
            s += "${" + var.name + "}";
            s += n.pieces[k + 1];
            continue;
          }
          if (!Var(var, &v)) return false;
          if (v.kind != ExprValue::Kind::String) {
            return Error(std::string("String value required for substituting variable '") + n.vars[k]->name + "', got " +
                         KindName(v.kind) + ".");
          }
          s += v.s;
          s += n.pieces[k + 1];
        }
        *out = ExprValue::String(std::move(s));
        return true;
      }
      case Node::Type::List: {
        std::vector<ExprValue> items;
        for (const auto& e : n.vars) {
          ExprValue v;
          if (!Eval(*e, &v)) return false;
          items.push_back(std::move(v));
        }
        std::string err;
        if (!Parser::MakeList(items, out, &err)) return Error(err);
        return true;
      }
      case Node::Type::Call:
        return Call(n, out);
    }
    return false;
  }

 private:
  const ExprVariables& vars_;
  ExprResult* result_;
  std::vector<std::string> stack_;  // variables being expanded, for cycles

  bool Error(const std::string& e) {
    result_->errors.push_back(e);
    return false;
  }

  void Use(const std::string& name) {
    if (std::find(result_->used_variables.begin(), result_->used_variables.end(), name) == result_->used_variables.end()) {
      result_->used_variables.push_back(name);
    }
  }

  bool Var(const Node& n, ExprValue* out) {
    Use(n.name);
    auto it = vars_.find(n.name);
    if (it == vars_.end()) {
      if (n.has_fallback) {
        if (!n.fallback_error.empty()) return Error(n.fallback_error);
        *out = n.fallback;
        return true;
      }
      return Error("No value for variable '" + n.name + "'");
    }
    const ExprValue& v = it->second;
    if (v.kind == ExprValue::Kind::String && IsVariableExpression(v.s)) {
      if (std::find(stack_.begin(), stack_.end(), n.name) != stack_.end()) {
        std::string chain;
        for (const auto& s : stack_) chain += "'" + s + "', ";
        return Error("Encountered circular variable substitutions: [" + chain + "'" + n.name + "']");
      }
      Parser p(v.s);
      std::string perr;
      NodePtr sub = p.ParseExpression(&perr);
      if (!sub) return Error(perr + " (in variable '" + n.name + "')");
      stack_.push_back(n.name);
      const bool ok = Eval(*sub, out);
      stack_.pop_back();
      return ok;
    }
    if (v.kind == ExprValue::Kind::None) return Error("Variable '" + n.name + "' has unsupported type");
    *out = v;
    return true;
  }

  // Evaluate without keeping errors; returns whether it succeeded.
  bool Quiet(const Node& n, ExprValue* out) {
    const std::size_t errs = result_->errors.size();
    const bool ok = Eval(n, out);
    result_->errors.resize(errs);
    if (!ok) *out = ExprValue();
    return ok;
  }

  bool BoolArg(const std::string& f, const Node& n, std::size_t index, bool* out) {
    ExprValue v;
    if (!Eval(n, &v)) return false;
    if (v.kind != ExprValue::Kind::Bool) {
      return Error(f + ": Invalid type " + KindName(v.kind) + " for argument " + std::to_string(index));
    }
    *out = v.b;
    return true;
  }

  static int Compare(const ExprValue& a, const ExprValue& b) {
    if (a.kind == ExprValue::Kind::Bool) return (a.b ? 1 : 0) - (b.b ? 1 : 0);
    if (a.kind == ExprValue::Kind::Int) return a.i < b.i ? -1 : (a.i > b.i ? 1 : 0);
    return a.s.compare(b.s) < 0 ? -1 : (a.s == b.s ? 0 : 1);
  }

  bool Call(const Node& n, ExprValue* out) {
    const std::string& f = n.name;
    const auto& args = n.vars;
    if (f == "defined") {
      bool all = true;
      for (std::size_t k = 0; k < args.size(); ++k) {
        ExprValue v;
        if (!Eval(*args[k], &v)) return false;
        if (v.kind != ExprValue::Kind::String) {
          return Error("defined: Invalid type " + std::string(KindName(v.kind)) + " for argument " + std::to_string(k));
        }
        Use(v.s);
        if (!vars_.count(v.s)) all = false;
      }
      *out = ExprValue::Bool(all);
      return true;
    }
    if (f == "if") {
      ExprValue c;
      if (!Eval(*args[0], &c)) return false;
      if (c.kind != ExprValue::Kind::Bool) return Error("if: Condition must be a boolean value");
      const std::size_t chosen = c.b ? 1 : 2;
      ExprValue a;
      ExprValue b;
      bool ok_chosen = true;
      ExprValue* vals[3] = {nullptr, &a, &b};
      for (std::size_t k = 1; k < args.size(); ++k) {
        if (k == chosen) {
          ok_chosen = Eval(*args[k], vals[k]);
        } else {
          Quiet(*args[k], vals[k]);
        }
      }
      if (chosen < args.size() && !ok_chosen) return false;
      if (args.size() == 3 && a.kind != ExprValue::Kind::None && b.kind != ExprValue::Kind::None && a.kind != b.kind) {
        return Error("if: if-value and else-value must evaluate to the same type or None.");
      }
      *out = chosen < args.size() ? *vals[chosen] : ExprValue();
      return true;
    }
    if (f == "and" || f == "or") {
      const bool is_and = f == "and";
      for (std::size_t k = 0; k < args.size(); ++k) {
        bool v = false;
        if (!BoolArg(f, *args[k], k, &v)) return false;
        if (v != is_and) {
          *out = ExprValue::Bool(v);
          return true;
        }
      }
      *out = ExprValue::Bool(is_and);
      return true;
    }
    if (f == "not") {
      ExprValue v;
      if (!Eval(*args[0], &v)) return false;
      if (v.kind != ExprValue::Kind::Bool) return Error(std::string("not: Invalid type ") + KindName(v.kind) + " for argument");
      *out = ExprValue::Bool(!v.b);
      return true;
    }
    ExprValue a;
    if (!Eval(*args[0], &a)) return false;
    ExprValue b;
    if (args.size() > 1 && !Eval(*args[1], &b)) return false;
    if (f == "eq" || f == "neq" || f == "lt" || f == "leq" || f == "gt" || f == "geq") {
      const bool equality = f == "eq" || f == "neq";
      if (IsList(a) || IsList(b)) return Error(f + ": Unsupported type for comparison");
      if (a.kind != b.kind) {
        return Error(f + ": Cannot compare values of type " + KindName(a.kind) + " and " + KindName(b.kind));
      }
      if (a.kind == ExprValue::Kind::None) {
        if (!equality) return Error(f + ": Comparison operation not supported for None");
        *out = ExprValue::Bool(f == "eq");
        return true;
      }
      const int c = Compare(a, b);
      bool r = false;
      if (f == "eq") r = c == 0;
      else if (f == "neq") r = c != 0;
      else if (f == "lt") r = c < 0;
      else if (f == "leq") r = c <= 0;
      else if (f == "gt") r = c > 0;
      else r = c >= 0;
      *out = ExprValue::Bool(r);
      return true;
    }
    if (f == "contains") {
      if (a.kind == ExprValue::Kind::String) {
        if (b.kind != ExprValue::Kind::String) return Error("contains: Invalid search value");
        *out = ExprValue::Bool(a.s.find(b.s) != std::string::npos);
        return true;
      }
      if (!IsList(a)) return Error("contains: Search target must be a list or string");
      bool found = false;
      switch (a.kind) {
        case ExprValue::Kind::EmptyList:
          break;
        case ExprValue::Kind::BoolList:
          if (b.kind != ExprValue::Kind::Bool) return Error("contains: Invalid search value");
          found = std::find(a.bools.begin(), a.bools.end(), b.b) != a.bools.end();
          break;
        case ExprValue::Kind::IntList:
          if (b.kind != ExprValue::Kind::Int) return Error("contains: Invalid search value");
          found = std::find(a.ints.begin(), a.ints.end(), b.i) != a.ints.end();
          break;
        default:
          if (b.kind != ExprValue::Kind::String) return Error("contains: Invalid search value");
          found = std::find(a.strings.begin(), a.strings.end(), b.s) != a.strings.end();
      }
      *out = ExprValue::Bool(found);
      return true;
    }
    if (f == "matches_regex") {
      std::vector<std::string> subjects;
      if (a.kind == ExprValue::Kind::String) {
        subjects.push_back(a.s);
      } else if (a.kind == ExprValue::Kind::StringList || a.kind == ExprValue::Kind::EmptyList) {
        subjects = a.strings;
      } else {
        return Error("matches_regex: Value to search must be string[] or string");
      }
      if (b.kind != ExprValue::Kind::String) return Error("matches_regex: Pattern to match must be a string");
      if (a.kind == ExprValue::Kind::EmptyList) {
        *out = ExprValue::Bool(false);  // untyped empty list: the pattern is not compiled
        return true;
      }
      std::regex re;
      try {
        re = std::regex(b.s, std::regex::extended);
      } catch (const std::regex_error&) {
        return Error("matches_regex: Invalid match pattern");
      }
      bool any = false;
      for (const auto& s : subjects) {
        if (std::regex_search(s, re)) {
          any = true;
          break;
        }
      }
      *out = ExprValue::Bool(any);
      return true;
    }
    if (f == "at") {
      if (a.kind != ExprValue::Kind::String && !IsList(a)) return Error("at: Value must be a list or string");
      if (b.kind != ExprValue::Kind::Int) return Error("at: Index must be an integer");
      const std::int64_t size =
          static_cast<std::int64_t>(a.kind == ExprValue::Kind::String ? a.s.size() : ListSize(a));
      std::int64_t idx = b.i < 0 ? b.i + size : b.i;
      if (idx < 0 || idx >= size) return Error("at: Index out of range");
      const auto u = static_cast<std::size_t>(idx);
      switch (a.kind) {
        case ExprValue::Kind::String: *out = ExprValue::String(std::string(1, a.s[u])); break;
        case ExprValue::Kind::BoolList: *out = ExprValue::Bool(a.bools[u]); break;
        case ExprValue::Kind::IntList: *out = ExprValue::Int(a.ints[u]); break;
        default: *out = ExprValue::String(a.strings[u]);
      }
      return true;
    }
    if (f == "len") {
      if (a.kind == ExprValue::Kind::String) {
        *out = ExprValue::Int(static_cast<std::int64_t>(a.s.size()));
        return true;
      }
      if (!IsList(a)) return Error("len: Unsupported type");
      *out = ExprValue::Int(static_cast<std::int64_t>(ListSize(a)));
      return true;
    }
    return Error("Unknown function " + f);
  }
};

}  // namespace

bool IsVariableExpression(const std::string& s) { return s.size() >= 2 && s.front() == '`' && s.back() == '`'; }

ExprResult EvaluateVariableExpression(const std::string& expression, const ExprVariables& variables) {
  ExprResult r;
  Parser p(expression);
  std::string err;
  NodePtr n = p.ParseExpression(&err);
  if (!n) {
    r.errors.push_back(err);
    return r;
  }
  Evaluator e(variables, &r);
  ExprValue v;
  if (e.Eval(*n, &v) && r.errors.empty()) {
    r.value = std::move(v);
  } else {
    r.value = ExprValue();
    if (r.errors.empty()) r.errors.push_back("evaluation failed");
  }
  return r;
}

ExprVariables VariablesFromDictionary(const freeusd::usdc::Dictionary& dict) {
  using freeusd::usdc::ValueType;
  ExprVariables out;
  for (std::size_t k = 0; k < dict.keys.size() && k < dict.values.size(); ++k) {
    const auto& v = dict.values[k];
    ExprValue e;  // None marks an unsupported type (an error only when used)
    switch (v.type) {
      case ValueType::String:
      case ValueType::Token:
        if (v.is_array) {
          e.kind = v.strings.empty() ? ExprValue::Kind::StringList : ExprValue::Kind::StringList;
          e.strings = v.strings;
        } else if (!v.strings.empty()) {
          e = ExprValue::String(v.strings[0]);
        }
        break;
      case ValueType::Int:
      case ValueType::Int64:
      case ValueType::UInt:
      case ValueType::UInt64:
      case ValueType::UChar:
        if (v.is_array) {
          e.kind = ExprValue::Kind::IntList;
          if (!v.ints.empty()) e.ints = v.ints;
          for (auto u : v.uints) e.ints.push_back(static_cast<std::int64_t>(u));
        } else if (!v.ints.empty()) {
          e = ExprValue::Int(v.ints[0]);
        } else if (!v.uints.empty()) {
          e = ExprValue::Int(static_cast<std::int64_t>(v.uints[0]));
        }
        break;
      case ValueType::Bool:
        if (v.is_array) {
          e.kind = ExprValue::Kind::BoolList;
          for (auto x : v.ints) e.bools.push_back(x != 0);
        } else if (!v.ints.empty()) {
          e = ExprValue::Bool(v.ints[0] != 0);
        }
        break;
      default:
        break;
    }
    out[dict.keys[k]] = std::move(e);
  }
  return out;
}

bool VariablesFromUsda(const std::string& dictionary_text, ExprVariables* out, std::string* err) {
  out->clear();
  if (dictionary_text.find_first_not_of(" \t\r\n") == std::string::npos) return true;
  const std::string doc = "#usda 1.0\n(\n    expressionVariables = " + dictionary_text + "\n)\n";
  freeusd::usdc::CrateDocument d;
  freeusd::usdc::UsdaImportError e;
  if (!freeusd::usdc::ImportUsda(doc, &d, &e)) {
    if (err) *err = "variables: " + e.message;
    return false;
  }
  const auto* root = d.FindSpec("/");
  const auto* v = root ? root->FindField("expressionVariables") : nullptr;
  if (v && v->dictionary) *out = VariablesFromDictionary(*v->dictionary);
  return true;
}

std::string EvaluateVariableExpressionJson(const std::string& expression, const std::string& dictionary_text) {
  ExprVariables vars;
  std::string err;
  ExprResult r;
  if (!VariablesFromUsda(dictionary_text, &vars, &err)) {
    r.errors.push_back(err);
  } else {
    r = EvaluateVariableExpression(expression, vars);
  }
  std::string o = "{\"value\":" + r.value.ToJson() + ",\"errors\":[";
  for (std::size_t k = 0; k < r.errors.size(); ++k) o += (k ? "," : "") + JsonString(r.errors[k]);
  return o + "]}";
}

}  // namespace freeusd::compose
