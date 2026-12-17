# Collections and path expressions

`freeusd::compose` evaluates OpenUSD-style collections and path expressions on a composed
stage (`include/freeusd/compose/collection.hpp`). Exposed through the C ABI
(`freeusd_composed_stage_collection_paths_json_utf8`, `freeusd_composed_stage_collection_includes`,
`freeusd_composed_stage_match_path_expression_json_utf8`) and in Python (`collection_paths`,
`collection_includes`, `match_path_expression`), Go (`CollectionPaths`, `CollectionIncludes`,
`MatchPathExpression`), Rust (`collection_paths`, `collection_includes`, `match_path_expression`)
and D (`collectionPaths`, `collectionIncludes`, `matchPathExpression`).

Written from the public UsdCollectionAPI and path expression documentation. Where the
documentation is silent, behavior was settled by comparing against OpenUSD 26.11 used only as a
local black box (`scripts/collection_openusd_conformance.py`); no OpenUSD output is stored.

## Path expressions

- Operators, tightest first: `~` complement, juxtaposition (implied union), `+` union,
  `&` intersection, `-` difference. Parentheses group. `~~` is a syntax error.
- Patterns: prim paths whose components are globs (`*`, `?`, `[abc]`, `[a-z]`, `[!a]`).
  `//` stands for any number of intermediate prims; a trailing `//` matches the prefix and
  everything below it, properties included. `.name` (a glob) matches properties.
- A component may carry one predicate in braces: `{model}`, `{kind:component}`,
  `{kind(component, group, strict=true)}`, `{isa:Gprim}`, `{isa(Xform, strict=true)}`,
  `{hasAPI:MaterialBindingAPI}`, `{specifier:def}`, `{variant(look=r*)}`, `{abstract}`,
  `{defined}`, `{group}`, combined with `not`, `and`, `or` and parentheses. A component that is
  only a predicate after `//` (`//{model}`) also tests properties; prim predicates are false for
  properties.
- `kind` compares kinds through the kind hierarchy (model > group > assembly, model >
  component) without checking the model hierarchy; `model` and `group` do check it.
- Relative patterns (`a/b`, `../W/a`) are anchored at the prim that owns the expression.
- `%/Prim:name` stands for that collection's membership expression; a collection that uses
  includes/excludes contributes nothing through a reference. `%_` matches nothing.

## Collections

- Includes, excludes or `includeRoot` make a rule-based collection; otherwise the membership
  expression decides (an `includes` relationship with no targets does not count).
- Rule-based membership: each included path carries the expansion rule of the collection that
  included it (`expandPrims`, `expandPrimsAndProperties`, `explicitOnly`). The nearest rule at
  or above a path decides. Included collections merge in with their own rules, later entries
  win, and the collection's own excludes win over everything. Including an expression-based
  collection contributes nothing.
- Included paths are reported over OpenUSD's default traversal: active, defined, non-abstract
  prims, instances but not what is below them. Properties named directly in includes are
  reported even when the prim does not have them.
- Expression-based collections report properties only with `expandPrimsAndProperties`.

## Status

- 191 of 200 random scenes match OpenUSD (each scene has 6 collections on a random prim tree
  with kinds, types, specifiers, variants, applied API schemas, inactive prims and a referenced
  asset). Every mismatch is about properties; prim membership matches on all 200.
- Known gaps: with `expandPrimsAndProperties`, OpenUSD's incremental evaluation gives
  properties results we do not model yet when an expression uses complements or predicates
  (for example `//{model} /W/a.foo` leaves out `/W/a.foo`); property membership when a
  rule-based collection mixes an `expandPrims` include with an `expandPrimsAndProperties`
  include from another collection. The generator avoids these cases so the check stays
  meaningful.
