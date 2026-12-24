/* SPDX-License-Identifier: MIT */
// usdcdump: print every spec and field of a .usdc file using the clean-room crate reader.
//
//   freeusd_usdcdump file.usdc          human-readable dump
//   freeusd_usdcdump --json file.usdc   JSON dump (used by conformance scripts)
//   freeusd_usdcdump --rewrite in.usdc out.usdc   decode and re-encode with the FreeUSD writer
//   freeusd_usdcdump --usda file.usdc   convert to USDA text
//   freeusd_usdcdump --from-usda in.usda out.usdc   parse USDA and write a crate
//   freeusd_usdcdump --compare a b   compare two layers (.usda or .usdc) spec by spec
//   --write-version 0.4.0 before --rewrite or --from-usda writes that crate version or the
//   lowest newer one the content needs

#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/writer.hpp"

namespace {

using freeusd::usdc::Dictionary;
using freeusd::usdc::ListOp;
using freeusd::usdc::Reference;
using freeusd::usdc::Value;

void json_string(std::ostringstream& os, const std::string& s) {
  os << '"';
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      os << '\\' << c;
    } else if (c < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "\\u%04x", c);
      os << buf;
    } else {
      os << c;
    }
  }
  os << '"';
}

void json_real(std::ostringstream& os, double v) {
  if (std::isnan(v)) {
    os << "\"nan\"";
  } else if (std::isinf(v)) {
    os << (v < 0 ? "\"-inf\"" : "\"inf\"");
  } else {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    os << buf;
  }
}

void json_value(std::ostringstream& os, const Value& v);

void json_dict(std::ostringstream& os, const Dictionary* d) {
  os << '{';
  if (d) {
    for (std::size_t i = 0; i < d->keys.size(); ++i) {
      if (i) os << ',';
      json_string(os, d->keys[i]);
      os << ':';
      json_value(os, d->values[i]);
    }
  }
  os << '}';
}

void json_ref(std::ostringstream& os, const Reference& r) {
  os << '[';
  json_string(os, r.asset_path);
  os << ',';
  json_string(os, r.prim_path);
  os << ',';
  json_real(os, r.layer_offset.offset);
  os << ',';
  json_real(os, r.layer_offset.scale);
  if (r.custom_data) {
    os << ',';
    json_dict(os, r.custom_data.get());
  }
  os << ']';
}

template <typename T, typename F>
void json_list(std::ostringstream& os, const std::vector<T>& items, F each) {
  os << '[';
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i) os << ',';
    each(items[i]);
  }
  os << ']';
}

void json_payload(std::ostringstream& os, const Value& v) {
  // Exactly one of the buffers is meaningful for a given type.
  if (!v.references.empty()) return json_list(os, v.references, [&](const Reference& r) { json_ref(os, r); });
  if (!v.strings.empty()) return json_list(os, v.strings, [&](const std::string& s) { json_string(os, s); });
  if (!v.reals.empty()) return json_list(os, v.reals, [&](double d) { json_real(os, d); });
  if (!v.ints.empty()) return json_list(os, v.ints, [&](std::int64_t i) { os << i; });
  if (!v.uints.empty()) return json_list(os, v.uints, [&](std::uint64_t u) { os << u; });
  if (!v.layer_offsets.empty()) {
    return json_list(os, v.layer_offsets, [&](const freeusd::usdc::LayerOffset& lo) {
      os << '[';
      json_real(os, lo.offset);
      os << ',';
      json_real(os, lo.scale);
      os << ']';
    });
  }
  if (v.dictionary) return json_dict(os, v.dictionary.get());
  if (v.list_op) {
    const ListOp& op = *v.list_op;
    os << "{\"header\":" << int(op.header);
    const std::pair<const char*, const Value*> lists[] = {
        {"explicit", &op.explicit_items}, {"added", &op.added_items},     {"prepended", &op.prepended_items},
        {"appended", &op.appended_items}, {"deleted", &op.deleted_items}, {"ordered", &op.ordered_items}};
    for (const auto& [name, items] : lists) {
      os << ",\"" << name << "\":";
      if (items->dictionary) {
        json_list(os, items->dictionary->values, [&](const Value& x) { json_value(os, x); });
      } else {
        json_payload(os, *items);
      }
    }
    os << '}';
    return;
  }
  if (v.time_samples) {
    os << '[';
    for (std::size_t i = 0; i < v.time_samples->times.size(); ++i) {
      if (i) os << ',';
      os << '[';
      json_real(os, v.time_samples->times[i]);
      os << ',';
      json_value(os, v.time_samples->values[i]);
      os << ']';
    }
    os << ']';
    return;
  }
  if (v.inner) return json_value(os, *v.inner);
  os << "[]";
}

void json_value(std::ostringstream& os, const Value& v) {
  os << "{\"t\":";
  json_string(os, freeusd::usdc::ValueTypeName(v.type));
  os << ",\"a\":" << (v.is_array ? "true" : "false") << ",\"v\":";
  json_payload(os, v);
  os << '}';
}

}  // namespace

bool LoadAny(const std::string& path, freeusd::usdc::CrateDocument* doc) {
  std::string err;
  if (path.size() > 5 && path.compare(path.size() - 5, 5, ".usda") == 0) {
    freeusd::usdc::UsdaImportError e;
    if (!freeusd::usdc::ImportUsdaFile(path, doc, &e)) {
      std::fprintf(stderr, "%s:%zu:%zu: %s\n", path.c_str(), e.line, e.column, e.message.c_str());
      return false;
    }
    return true;
  }
  if (!freeusd::usdc::ReadCrateFile(path, doc, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return false;
  }
  return true;
}

int main(int argc, char** argv) {
  freeusd::usdc::WriteOptions wopts;
  std::vector<char*> args(argv, argv + argc);
  if (args.size() >= 3 && std::string(args[1]) == "--write-version") {
    if (!freeusd::usdc::ParseCrateVersion(args[2], &wopts.version)) {
      std::fprintf(stderr, "bad crate version '%s'\n", args[2]);
      return 2;
    }
    args.erase(args.begin() + 1, args.begin() + 3);
  }
  argc = static_cast<int>(args.size());
  argv = args.data();
  if (argc == 4 && std::string(argv[1]) == "--from-usda") {
    freeusd::usdc::CrateDocument doc;
    std::string err;
    if (!LoadAny(argv[2], &doc)) return 1;
    if (!freeusd::usdc::WriteCrateFile(doc, argv[3], &err, wopts)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    return 0;
  }
  if (argc == 4 && std::string(argv[1]) == "--compare") {
    freeusd::usdc::CrateDocument a, b;
    if (!LoadAny(argv[2], &a) || !LoadAny(argv[3], &b)) return 1;
    std::string diff;
    if (!freeusd::usdc::DocumentsEquivalent(a, b, &diff)) {
      std::printf("DIFFERENT: %s\n", diff.c_str());
      return 3;
    }
    std::printf("EQUIVALENT\n");
    return 0;
  }
  if (argc == 4 && std::string(argv[1]) == "--rewrite") {
    freeusd::usdc::CrateDocument doc;
    std::string err;
    if (!freeusd::usdc::ReadCrateFile(argv[2], &doc, &err) || !freeusd::usdc::WriteCrateFile(doc, argv[3], &err, wopts)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "--usda") {
    freeusd::usdc::CrateDocument doc;
    std::string err;
    if (!freeusd::usdc::ReadCrateFile(argv[2], &doc, &err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 1;
    }
    std::fputs(freeusd::usdc::ExportToUsda(doc).c_str(), stdout);
    return 0;
  }
  bool json = false;
  const char* path = nullptr;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--json") json = true;
    else path = argv[i];
  }
  if (!path) {
    std::fprintf(stderr, "usage: %s [--json] file.usdc\n", argv[0]);
    return 2;
  }
  freeusd::usdc::CrateDocument doc;
  std::string err;
  if (!freeusd::usdc::ReadCrateFile(path, &doc, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  if (!json) {
    std::fputs(freeusd::usdc::DumpCrateDocument(doc).c_str(), stdout);
    return 0;
  }
  std::ostringstream os;
  os << "{\"version\":[" << int(doc.version.major) << ',' << int(doc.version.minor) << ',' << int(doc.version.patch)
     << "],\"specs\":[";
  for (std::size_t s = 0; s < doc.specs.size(); ++s) {
    const auto& spec = doc.specs[s];
    if (s) os << ',';
    os << "{\"path\":";
    json_string(os, spec.path);
    os << ",\"form\":";
    json_string(os, freeusd::usdc::SpecFormName(spec.form));
    os << ",\"fields\":{";
    for (std::size_t f = 0; f < spec.fields.size(); ++f) {
      if (f) os << ',';
      json_string(os, spec.fields[f].name);
      os << ':';
      json_value(os, spec.fields[f].value);
    }
    os << "}}";
  }
  os << "]}\n";
  std::fputs(os.str().c_str(), stdout);
  return 0;
}
