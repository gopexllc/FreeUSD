/* SPDX-License-Identifier: MIT */
#include "freeusd/ar/packageUtils.hpp"

#include <fstream>
#include <iterator>

#include "freeusd/usdz/package.hpp"

namespace freeusd::ar {
namespace {

bool EscapedAt(std::string_view s, std::size_t i) {
  // A character is escaped when an odd number of backslashes precede it.
  std::size_t n = 0;
  while (i > n && s[i - n - 1] == '\\') ++n;
  return (n % 2) == 1;
}

std::string Escape(std::string_view s) {
  std::string out;
  for (char c : s) {
    if (c == '[' || c == ']') out += '\\';
    out += c;
  }
  return out;
}

std::string Unescape(std::string_view s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '[' || s[i + 1] == ']')) continue;
    out += s[i];
  }
  return out;
}

// Index of the '[' that matches the final ']' at s.size() - 1, or npos.
std::size_t OuterOpen(std::string_view s) {
  int depth = 0;
  for (std::size_t i = s.size(); i-- > 0;) {
    if (EscapedAt(s, i)) continue;
    if (s[i] == ']') ++depth;
    else if (s[i] == '[' && --depth == 0) return i;
  }
  return std::string_view::npos;
}

std::string Normalize(const std::string& path) {
  const bool abs = !path.empty() && path[0] == '/';
  std::vector<std::string> parts;
  std::string cur;
  auto flush = [&] {
    if (cur.empty() || cur == ".") {
    } else if (cur == "..") {
      if (!parts.empty() && parts.back() != "..") parts.pop_back();
      else if (!abs) parts.push_back("..");
    } else {
      parts.push_back(cur);
    }
    cur.clear();
  };
  for (char c : path) {
    if (c == '/') flush();
    else cur += c;
  }
  flush();
  std::string out = abs ? "/" : "";
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i) out += "/";
    out += parts[i];
  }
  return out.empty() ? (abs ? "/" : ".") : out;
}

bool IsAbsoluteOrUri(std::string_view p) {
  if (p.find("://") != std::string_view::npos) return true;
  if (!p.empty() && (p[0] == '/' || p[0] == '\\')) return true;
  return p.size() > 2 && p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

bool ReadFileBytes(const std::string& path, std::vector<std::uint8_t>* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

}  // namespace

bool IsPackageRelativePath(std::string_view path) {
  if (path.empty() || path.back() != ']' || EscapedAt(path, path.size() - 1)) return false;
  return OuterOpen(path) != std::string_view::npos;
}

std::pair<std::string, std::string> SplitPackageRelativePathInner(std::string_view path) {
  if (!IsPackageRelativePath(path)) return {std::string(path), std::string()};
  // Descend to the innermost bracket pair.
  std::string prefix_close;  // closing brackets to re-append to the package part
  std::size_t base = 0;
  std::string_view cur = path;
  for (;;) {
    const std::size_t open = OuterOpen(cur);
    const std::string_view inner = cur.substr(open + 1, cur.size() - open - 2);
    if (!IsPackageRelativePath(inner)) {
      const std::string package = std::string(path.substr(0, base + open)) + prefix_close;
      return {package.empty() ? std::string() : package, Unescape(inner)};
    }
    base += open + 1;
    prefix_close = "]" + prefix_close;
    // The package part keeps everything up to the innermost '['.
    cur = inner;
  }
}

std::pair<std::string, std::string> SplitPackageRelativePathOuter(std::string_view path) {
  if (!IsPackageRelativePath(path)) return {std::string(path), std::string()};
  // The outermost package ends at the first unescaped '['.
  for (std::size_t i = 0; i < path.size(); ++i) {
    if (path[i] == '[' && !EscapedAt(path, i)) {
      std::string_view inner = path.substr(i + 1, path.size() - i - 2);
      if (!IsPackageRelativePath(inner)) return {std::string(path.substr(0, i)), Unescape(inner)};
      // Nested: the next package's own name is unescaped; deeper levels stay escaped.
      std::size_t j = 0;
      while (j < inner.size() && !(inner[j] == '[' && !EscapedAt(inner, j))) ++j;
      return {std::string(path.substr(0, i)), Unescape(inner.substr(0, j)) + std::string(inner.substr(j))};
    }
  }
  return {std::string(path), std::string()};
}

std::string JoinPackageRelativePath(std::string_view package_path, std::string_view packaged_path) {
  return JoinPackageRelativePath(std::vector<std::string>{std::string(package_path), std::string(packaged_path)});
}

std::string JoinPackageRelativePath(const std::vector<std::string>& paths) {
  std::string out;
  for (const auto& p : paths) {
    if (p.empty()) continue;
    if (out.empty()) {
      out = p;
    } else {
      // Insert before the closing brackets of what we have so far.
      // Nest into the innermost packaged path: insert before the run of closing brackets.
      // (Like OpenUSD, the run is counted without regard to escapes.)
      std::string base = out;
      std::size_t n = 0;
      while (n < base.size() && base[base.size() - 1 - n] == ']') ++n;
      const std::string tail(n, ']');
      base.resize(base.size() - n);
      const std::string piece = IsPackageRelativePath(p) ? p : Escape(p);
      out = base + "[" + piece + "]" + tail;
    }
  }
  return out;
}

std::string AnchorAssetPath(std::string_view asset_path, std::string_view anchor) {
  if (asset_path.empty()) return std::string();
  if (IsPackageRelativePath(asset_path)) {
    const auto [outer, inner] = SplitPackageRelativePathOuter(asset_path);
    return JoinPackageRelativePath(AnchorAssetPath(outer, anchor), inner);
  }
  if (IsAbsoluteOrUri(asset_path)) {
    if (asset_path.find("://") != std::string_view::npos) return std::string(asset_path);
    if (asset_path.size() > 2 && asset_path[1] == ':') return std::string(asset_path);
    return Normalize(std::string(asset_path));
  }
  if (IsPackageRelativePath(anchor)) {
    const auto [package, inner] = SplitPackageRelativePathInner(anchor);
    const std::size_t slash = inner.rfind('/');
    const std::string dir = slash == std::string::npos ? std::string() : inner.substr(0, slash + 1);
    std::string anchored = Normalize(dir + std::string(asset_path));
    return JoinPackageRelativePath(package, anchored);
  }
  const std::size_t slash = anchor.rfind('/');
  const std::string dir = slash == std::string_view::npos ? std::string() : std::string(anchor.substr(0, slash + 1));
  return Normalize(dir + std::string(asset_path));
}

bool ReadAsset(const std::string& path, std::vector<std::uint8_t>* out, std::string* err) {
  std::vector<std::string> chain;
  std::string rest = path;
  while (IsPackageRelativePath(rest)) {
    auto [outer, inner] = SplitPackageRelativePathOuter(rest);
    chain.push_back(std::move(outer));
    rest = std::move(inner);
  }
  chain.push_back(rest);
  if (!ReadFileBytes(chain[0], out)) {
    if (err) *err = "cannot open @" + chain[0] + "@";
    return false;
  }
  std::string where = chain[0];
  for (std::size_t i = 1; i < chain.size(); ++i) {
    freeusd::usdz::Package pkg;
    std::string perr;
    if (!pkg.Open(out->data(), out->size(), &perr)) {
      if (err) *err = where + ": " + (perr.empty() ? std::string("not a package") : perr);
      return false;
    }
    const freeusd::usdz::Entry* e = pkg.Find(chain[i]);
    if (!e) {
      if (err) *err = where + ": no package entry '" + chain[i] + "'";
      return false;
    }
    *out = pkg.Read(*e);
    where += "[" + chain[i] + "]";
  }
  return true;
}

bool AssetExists(const std::string& path) {
  std::vector<std::uint8_t> bytes;
  return ReadAsset(path, &bytes, nullptr);
}

}  // namespace freeusd::ar
