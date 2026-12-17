// SPDX-License-Identifier: MIT
// UsdGeom transforms and bounds on a composed stage. See docs/geom-bounds.md.

#include "freeusd/compose/geom.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "freeusd/compose/json.hpp"
#include "freeusd/gf/quatd.hpp"

namespace freeusd::compose {

namespace {

using gf::Matrix4d;
using Vec = std::array<double, 3>;

bool Get(const ComposedStage& s, const std::string& prim, const std::string& name, double time, usdc::Value* v) {
  return s.ResolveAtTimeOrFallback(prim + "." + name, time, v);
}

double Real(const ComposedStage& s, const std::string& prim, const std::string& name, double time, double dflt) {
  usdc::Value v;
  if (Get(s, prim, name, time, &v) && !v.reals.empty()) return v.reals[0];
  if (Get(s, prim, name, time, &v) && !v.ints.empty()) return static_cast<double>(v.ints[0]);
  return dflt;
}

std::string Token(const ComposedStage& s, const std::string& prim, const std::string& name, double time,
                  const std::string& dflt) {
  usdc::Value v;
  if (Get(s, prim, name, time, &v) && !v.strings.empty()) return v.strings[0];
  return dflt;
}

std::string Parent(const std::string& path) {
  const std::size_t k = path.rfind('/');
  return k == 0 ? std::string("/") : path.substr(0, k);
}

Matrix4d Mul(const Matrix4d& a, const Matrix4d& b) { return Matrix4d::Multiply(a, b); }

Matrix4d Inverse(const Matrix4d& m) {
  Matrix4d out;
  if (!m.GetInverse(&out)) return Matrix4d::Identity();
  return out;
}

double Det3(const Matrix4d& m) {
  const auto& a = m.m;
  return a[0] * (a[5] * a[10] - a[6] * a[9]) - a[1] * (a[4] * a[10] - a[6] * a[8]) + a[2] * (a[4] * a[9] - a[5] * a[8]);
}

// Matrix of one op from its value. False when the value does not fit the op.
bool OpMatrix(const std::string& type, const usdc::Value& v, Matrix4d* out) {
  const auto& r = v.reals;
  auto need = [&](std::size_t n) { return r.size() >= n; };
  if (type == "translate") {
    if (!need(3)) return false;
    *out = Matrix4d::Translate(r[0], r[1], r[2]);
  } else if (type == "translateX" || type == "translateY" || type == "translateZ") {
    if (!need(1)) return false;
    const int ax = type.back() - 'X';
    *out = Matrix4d::Translate(ax == 0 ? r[0] : 0, ax == 1 ? r[0] : 0, ax == 2 ? r[0] : 0);
  } else if (type == "scale") {
    if (!need(3)) return false;
    *out = Matrix4d::Scale(r[0], r[1], r[2]);
  } else if (type == "scaleX" || type == "scaleY" || type == "scaleZ") {
    if (!need(1)) return false;
    const int ax = type.back() - 'X';
    *out = Matrix4d::Scale(ax == 0 ? r[0] : 1, ax == 1 ? r[0] : 1, ax == 2 ? r[0] : 1);
  } else if (type == "rotateX") {
    if (!need(1)) return false;
    *out = Matrix4d::RotateDegreesX(r[0]);
  } else if (type == "rotateY") {
    if (!need(1)) return false;
    *out = Matrix4d::RotateDegreesY(r[0]);
  } else if (type == "rotateZ") {
    if (!need(1)) return false;
    *out = Matrix4d::RotateDegreesZ(r[0]);
  } else if (type.size() == 9 && type.compare(0, 6, "rotate") == 0) {
    if (!need(3)) return false;
    const std::string o = type.substr(6);
    if (o == "XYZ") *out = Matrix4d::RotateDegreesXYZ(r[0], r[1], r[2]);
    else if (o == "XZY") *out = Matrix4d::RotateDegreesXZY(r[0], r[1], r[2]);
    else if (o == "YXZ") *out = Matrix4d::RotateDegreesYXZ(r[0], r[1], r[2]);
    else if (o == "YZX") *out = Matrix4d::RotateDegreesYZX(r[0], r[1], r[2]);
    else if (o == "ZXY") *out = Matrix4d::RotateDegreesZXY(r[0], r[1], r[2]);
    else if (o == "ZYX") *out = Matrix4d::RotateDegreesZYX(r[0], r[1], r[2]);
    else return false;
  } else if (type == "orient") {
    if (!need(4)) return false;
    // Stored imaginary part first, real part last. Like OpenUSD, the rotation is taken about the
    // imaginary part's direction by 2 acos(real): a quaternion that is not quite unit length
    // (common with half and float storage) keeps its real part.
    const double w = std::max(-1.0, std::min(1.0, r[3]));
    const double len = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (len == 0) {
      *out = Matrix4d::Identity();
    } else {
      const double sn = std::sqrt(std::max(0.0, 1 - w * w)) / len;
      *out = Matrix4d::FromUnitQuaternion(gf::Quatd(w, r[0] * sn, r[1] * sn, r[2] * sn));
    }
  } else if (type == "transform") {
    if (!need(16)) return false;
    std::copy(r.begin(), r.begin() + 16, out->m.begin());
  } else {
    return false;
  }
  return true;
}

void Transform(Vec* lo, Vec* hi, const Matrix4d& m) {
  Vec a{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::infinity()};
  Vec b{-a[0], -a[1], -a[2]};
  for (int c = 0; c < 8; ++c) {
    const double p[3] = {(c & 1) ? (*hi)[0] : (*lo)[0], (c & 2) ? (*hi)[1] : (*lo)[1], (c & 4) ? (*hi)[2] : (*lo)[2]};
    for (int k = 0; k < 3; ++k) {
      const double x = p[0] * m.m[static_cast<std::size_t>(k)] + p[1] * m.m[static_cast<std::size_t>(4 + k)] +
                       p[2] * m.m[static_cast<std::size_t>(8 + k)] + m.m[static_cast<std::size_t>(12 + k)];
      a[static_cast<std::size_t>(k)] = std::min(a[static_cast<std::size_t>(k)], x);
      b[static_cast<std::size_t>(k)] = std::max(b[static_cast<std::size_t>(k)], x);
    }
  }
  *lo = a;
  *hi = b;
}

double Volume(const OrientedBox& b) {
  if (b.IsEmpty()) return 0;
  return (b.max[0] - b.min[0]) * (b.max[1] - b.min[1]) * (b.max[2] - b.min[2]) * std::fabs(Det3(b.matrix));
}

// \p b expressed in the space of \p a, combined with \p a.
OrientedBox InSpaceOf(const OrientedBox& a, const OrientedBox& b) {
  OrientedBox out = a;
  Vec lo = b.min, hi = b.max;
  Transform(&lo, &hi, Mul(b.matrix, Inverse(a.matrix)));
  for (int k = 0; k < 3; ++k) {
    out.min[static_cast<std::size_t>(k)] = std::min(out.min[static_cast<std::size_t>(k)], lo[static_cast<std::size_t>(k)]);
    out.max[static_cast<std::size_t>(k)] = std::max(out.max[static_cast<std::size_t>(k)], hi[static_cast<std::size_t>(k)]);
  }
  return out;
}

bool Traversable(const ComposedStage& s, const ComposedPrim& p) {
  if (!p.active || !p.loaded) return false;
  if (p.path != "/" && s.ResolveSpecifier(p.path) != 0) return false;  // over and class prims
  return true;
}

// Children of a prim, following an instance into its prototype (instance proxies).
std::vector<std::string> Children(const ComposedStage& s, const std::string& path) {
  std::vector<std::string> out;
  const ComposedPrim* p = s.GetPrim(path);
  if (!p) return out;
  const ComposedPrim* src = p;
  if (p->instance) src = s.GetPrim(p->prototype);
  if (!src) return out;
  for (const auto& c : src->children) out.push_back((path == "/" ? "" : path) + "/" + c);
  return out;
}

bool HasAuthored(const ComposedStage& s, const std::string& attr) {
  usdc::Value v;
  return s.ResolveDefault(attr, &v) || !s.ResolveTimeSamples(attr).empty();
}

// Every counted extent at or below \p path, each with its local-to-world transform.
void Collect(const ComposedStage& s, const std::string& path, double time, const std::vector<std::string>& purposes,
             std::vector<OrientedBox>* out) {
  if (path != "/" && s.IsA(path, "Boundable")) {
    // A boundable prim's extent stands for its whole subtree: its children are not visited.
    Vec lo, hi;
    if (std::find(purposes.begin(), purposes.end(), ComputePurpose(s, path)) != purposes.end() &&
        ComputeExtent(s, path, time, &lo, &hi)) {
      OrientedBox b;
      b.min = lo;
      b.max = hi;
      b.matrix = ComputeLocalToWorldTransform(s, path, time);
      out->push_back(b);
    }
    return;
  }
  // Only a defined prim's descendants count: the prim and all its ancestors are defs.
  for (std::string p = path; p != "/" && !p.empty(); p = Parent(p)) {
    if (s.ResolveSpecifier(p) != 0) return;
  }
  for (const auto& c : Children(s, path)) {
    const ComposedPrim* cp = s.GetPrim(c);
    if (!cp || !Traversable(s, *cp)) continue;
    if (s.IsA(c, "Imageable") && Token(s, c, "visibility", time, "inherited") == "invisible") continue;
    Collect(s, c, time, purposes, out);
  }
}

// World bound: a single boundable prim keeps its oriented box; boxes of several prims are
// aligned to the world axes and unioned.
OrientedBox World(const ComposedStage& s, const std::string& path, double time, const std::vector<std::string>& purposes) {
  std::vector<OrientedBox> boxes;
  Collect(s, path, time, purposes, &boxes);
  if (boxes.size() == 1) return boxes[0];
  OrientedBox box;
  for (const auto& b : boxes) box = OrientedBox::Combine(box, b.Aligned());
  return box;
}

std::string Num(double d) {
  if (d == 0) return "0";
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.17g", d);
  return buf;
}

std::string MatrixJson(const Matrix4d& m) {
  std::string out = "[";
  for (int i = 0; i < 16; ++i) out += (i ? "," : "") + Num(m.m[static_cast<std::size_t>(i)]);
  return out + "]";
}

}  // namespace

std::vector<XformOp> OrderedXformOps(const ComposedStage& stage, const std::string& prim_path, bool* resets) {
  std::vector<XformOp> ops;
  if (resets) *resets = false;
  usdc::Value order;
  if (!stage.ResolveAtTimeOrFallback(prim_path + ".xformOpOrder", 0, &order)) return ops;
  for (const auto& entry : order.strings) {
    if (entry == "!resetXformStack!") {
      ops.clear();
      if (resets) *resets = true;
      continue;
    }
    XformOp op;
    std::string name = entry;
    if (name.compare(0, 8, "!invert!") == 0) {
      op.invert = true;
      name = name.substr(8);
    }
    op.attr = name;
    if (name.compare(0, 8, "xformOp:") == 0) {
      const std::string rest = name.substr(8);
      op.type = rest.substr(0, rest.find(':'));
    }
    ops.push_back(op);
  }
  return ops;
}

bool ComputeLocalTransform(const ComposedStage& stage, const std::string& prim_path, double time, Matrix4d* out,
                           bool* resets, std::string* err) {
  *out = Matrix4d::Identity();
  if (resets) *resets = false;
  if (prim_path == "/" || !stage.IsA(prim_path, "Xformable")) return true;
  bool ok = true;
  for (const auto& op : OrderedXformOps(stage, prim_path, resets)) {
    usdc::Value v;
    Matrix4d m;
    if (!stage.ResolveAtTime(prim_path + "." + op.attr, time, &v) || !OpMatrix(op.type, v, &m)) {
      if (err) *err = "cannot evaluate " + prim_path + "." + op.attr;
      ok = false;
      continue;
    }
    // OpenUSD v26.11 inverts the single-axis scale ops (scaleX, scaleY, scaleZ) by negating the
    // value, like translate, rather than taking the reciprocal; FreeUSD matches it.
    if (op.invert && (op.type == "scaleX" || op.type == "scaleY" || op.type == "scaleZ")) {
      usdc::Value neg = v;
      for (auto& x : neg.reals) x = -x;
      OpMatrix(op.type, neg, &m);
    } else if (op.invert) {
      m = Inverse(m);
    }
    // Ops listed first are applied last to a point.
    *out = Mul(m, *out);
  }
  return ok;
}

Matrix4d ComputeLocalToWorldTransform(const ComposedStage& stage, const std::string& prim_path, double time) {
  Matrix4d world = Matrix4d::Identity();
  for (std::string p = prim_path; p != "/" && !p.empty(); p = Parent(p)) {
    Matrix4d local;
    bool resets = false;
    ComputeLocalTransform(stage, p, time, &local, &resets);
    world = Mul(world, local);
    if (resets) break;
  }
  return world;
}

OrientedBox OrientedBox::Aligned() const {
  OrientedBox out;
  if (IsEmpty()) return out;
  out.min = min;
  out.max = max;
  Transform(&out.min, &out.max, matrix);
  return out;
}

OrientedBox OrientedBox::Combine(const OrientedBox& a, const OrientedBox& b) {
  if (a.IsEmpty()) return b;
  if (b.IsEmpty()) return a;
  if (a.matrix == b.matrix) return InSpaceOf(a, b);
  const OrientedBox in_a = InSpaceOf(a, b), in_b = InSpaceOf(b, a);
  return Volume(in_b) < Volume(in_a) ? in_b : in_a;
}

bool ComputeExtent(const ComposedStage& s, const std::string& path, double time, Vec* lo, Vec* hi) {
  usdc::Value v;
  if (s.ResolveAtTime(path + ".extent", time, &v) && v.reals.size() >= 6) {
    *lo = {v.reals[0], v.reals[1], v.reals[2]};
    *hi = {v.reals[3], v.reals[4], v.reals[5]};
    return true;
  }
  Value tn;
  const std::string type = s.ResolveField(path, "typeName", &tn) && !tn.strings.empty() ? tn.strings[0] : "";
  auto along = [&](double radius, double half) {
    const std::string axis = Token(s, path, "axis", time, "Z");
    *lo = {-radius, -radius, -radius};
    *hi = {radius, radius, radius};
    const std::size_t k = axis == "X" ? 0 : axis == "Y" ? 1 : 2;
    (*lo)[k] = -half;
    (*hi)[k] = half;
    return true;
  };
  if (type == "Cube") {
    const double h = Real(s, path, "size", time, 2) * 0.5;
    *lo = {-h, -h, -h};
    *hi = {h, h, h};
    return true;
  }
  if (type == "Sphere") {
    const double r = Real(s, path, "radius", time, 1);
    *lo = {-r, -r, -r};
    *hi = {r, r, r};
    return true;
  }
  if (type == "Cylinder" || type == "Cone") {
    return along(Real(s, path, "radius", time, 1), Real(s, path, "height", time, 2) * 0.5);
  }
  if (type == "Capsule") {
    const double r = Real(s, path, "radius", time, 0.5);
    return along(r, Real(s, path, "height", time, 1) * 0.5 + r);
  }
  if (type == "Cylinder_1") {
    const double r = std::max(Real(s, path, "radiusTop", time, 1), Real(s, path, "radiusBottom", time, 1));
    return along(r, Real(s, path, "height", time, 2) * 0.5);
  }
  if (type == "Plane") {
    const double w = Real(s, path, "width", time, 2) * 0.5, l = Real(s, path, "length", time, 2) * 0.5;
    const std::string axis = Token(s, path, "axis", time, "Z");
    if (axis == "X") *lo = {0, -l, -w}, *hi = {0, l, w};
    else if (axis == "Y") *lo = {-w, 0, -l}, *hi = {w, 0, l};
    else *lo = {-w, -l, 0}, *hi = {w, l, 0};
    return true;
  }
  if (s.IsA(path, "PointBased")) {
    usdc::Value pts;
    if (!s.ResolveAtTime(path + ".points", time, &pts) || pts.reals.size() < 3) return false;
    const std::size_t n = pts.reals.size() / 3;
    std::vector<double> pad(n, 0.0);
    usdc::Value w;
    const bool has_w = s.ResolveAtTime(path + ".widths", time, &w) && !w.reals.empty();
    if (type == "Points" && has_w) {
      if (w.reals.size() != n) return false;
      for (std::size_t i = 0; i < n; ++i) pad[i] = w.reals[i] * 0.5;
    } else if (s.IsA(path, "Curves") && has_w) {
      const double m = *std::max_element(w.reals.begin(), w.reals.end()) * 0.5;
      std::fill(pad.begin(), pad.end(), m);
    }
    *lo = {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
           std::numeric_limits<double>::infinity()};
    *hi = {-(*lo)[0], -(*lo)[1], -(*lo)[2]};
    for (std::size_t i = 0; i < n; ++i) {
      for (std::size_t k = 0; k < 3; ++k) {
        (*lo)[k] = std::min((*lo)[k], pts.reals[i * 3 + k] - pad[i]);
        (*hi)[k] = std::max((*hi)[k], pts.reals[i * 3 + k] + pad[i]);
      }
    }
    return true;
  }
  return false;
}

std::string ComputePurpose(const ComposedStage& stage, const std::string& prim_path) {
  // A prim's own authored purpose wins; otherwise it takes the nearest ancestor's authored one.
  for (std::string p = prim_path; p != "/" && !p.empty(); p = Parent(p)) {
    if (stage.IsA(p, "Imageable") && HasAuthored(stage, p + ".purpose")) return Token(stage, p, "purpose", 0, "default");
  }
  return "default";
}

std::string ComputeVisibility(const ComposedStage& stage, const std::string& prim_path, double time) {
  for (std::string p = prim_path; p != "/" && !p.empty(); p = Parent(p)) {
    if (stage.IsA(p, "Imageable") && Token(stage, p, "visibility", time, "inherited") == "invisible") return "invisible";
  }
  return "inherited";
}

OrientedBox ComputeUntransformedBound(const ComposedStage& stage, const std::string& prim_path, double time,
                                      const std::vector<std::string>& purposes) {
  OrientedBox b = World(stage, prim_path, time, purposes);
  b.matrix = Mul(b.matrix, Inverse(ComputeLocalToWorldTransform(stage, prim_path, time)));
  return b;
}

OrientedBox ComputeWorldBound(const ComposedStage& stage, const std::string& prim_path, double time,
                              const std::vector<std::string>& purposes) {
  return World(stage, prim_path, time, purposes);
}

std::string GeomToJson(const ComposedStage& stage, double time, const std::vector<std::string>& purposes) {
  std::string out = "{\"prims\":[";
  bool first = true;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || p.path.compare(0, 12, "/__Prototype") == 0) continue;
    Matrix4d local;
    bool resets = false;
    ComputeLocalTransform(stage, p.path, time, &local, &resets);
    const OrientedBox b = ComputeWorldBound(stage, p.path, time, purposes).Aligned();
    out += first ? "" : ",\n";
    first = false;
    out += "{\"path\":\"" + p.path + "\",\"local\":" + MatrixJson(local) +
           ",\"world\":" + MatrixJson(ComputeLocalToWorldTransform(stage, p.path, time)) +
           ",\"resets\":" + (resets ? "true" : "false") + ",\"bound\":";
    if (b.IsEmpty()) {
      out += "null";
    } else {
      out += "[[" + Num(b.min[0]) + "," + Num(b.min[1]) + "," + Num(b.min[2]) + "],[" + Num(b.max[0]) + "," +
             Num(b.max[1]) + "," + Num(b.max[2]) + "]]";
    }
    out += ",\"purpose\":\"" + ComputePurpose(stage, p.path) + "\",\"visibility\":\"" +
           ComputeVisibility(stage, p.path, time) + "\"}";
  }
  return out + "]}";
}

}  // namespace freeusd::compose
