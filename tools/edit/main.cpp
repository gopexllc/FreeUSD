// SPDX-License-Identifier: MIT
// Apply an edit script to a stage with freeusd::compose::StageEditor and save it.
//
//   freeusd_edit script.tsv
//
// One command per line, fields separated by tabs (used by scripts/edit_openusd_conformance.py):
//   open <root> | new <root> | target <layer> | variant <prim> <set> <name> | novariant
//   define <path> [type] | over <path> | class <path> | remove <path>
//   attr <path> <type> <custom 0|1> <uniform 0|1> | set <path> <literal> | setat <path> <time> <literal>
//   clear <path> | rel <path> <custom 0|1> | targets <path> [target ...] | addtarget <path> <target> <pos>
//   meta <path> <field> <literal> | arc <prim> <kind> <item> <pos> | api <prim> <schema>
//   addvariant <prim> <set> <name> | select <prim> <set> <name> | sublayer <asset> | save
// <pos> is 0 front of prepend, 1 back of prepend, 2 front of append, 3 back of append.

#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "freeusd/compose/edit.hpp"

using namespace freeusd::compose;

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s script.tsv\n", argv[0]);
    return 2;
  }
  std::ifstream in(argv[1]);
  std::string line;
  std::unique_ptr<StageEditor> ed;
  int n = 0, failures = 0;
  while (std::getline(in, line)) {
    ++n;
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string part;
    while (std::getline(ss, part, '\t')) f.push_back(part);
    const std::string& c = f[0];
    std::string err;
    bool ok = true;
    if (c == "open" || c == "new") {
      ed = c == "open" ? StageEditor::Open(f.size() > 1 ? f[1] : "", &err)
                       : StageEditor::CreateNew(f.size() > 1 ? f[1] : "", &err);
      ok = ed != nullptr;
    } else if (!ed) {
      err = "no stage";
      ok = false;
    } else {
      ok = ed->Apply(f, &err);
    }
    if (!ok) {
      std::fprintf(stderr, "line %d (%s): %s\n", n, c.c_str(), err.c_str());
      ++failures;
    }
  }
  return failures ? 1 : 0;
}
