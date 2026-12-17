// SPDX-License-Identifier: MIT
// UsdSkel evaluation. Behavior checked as a black box against OpenUSD v26.11
// (scripts/skel_openusd_conformance.py); see docs/skel-evaluation.md.

#include "freeusd/compose/skel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "freeusd/compose/geom.hpp"
#include "freeusd/gf/quatd.hpp"

namespace freeusd::compose {
namespace {

using gf::Matrix4d;
using freeusd::usdc::Value;

std::string Parent(const std::string& path) {
  const std::size_t s = path.rfind('/');
  return s == 0 ? "/" : path.substr(0, s);
}

Matrix4d Mul(const Matrix4d& a, const Matrix4d& b) { return Matrix4d::Multiply(a, b); }

Matrix4d Inverse(const Matrix4d& m) {
  Matrix4d out;
  if (!m.GetInverse(&out)) return Matrix4d::Identity();
  return out;
}

bool Get(const ComposedStage& stage, const std::string& attr, double time, Value* v) {
  return stage.ResolveAtTimeOrFallback(attr, time, v);
}

std::vector<Matrix4d> Matrices(const Value& v) {
  std::vector<Matrix4d> out(v.reals.size() / 16);
  for (std::size_t i = 0; i < out.size(); ++i) std::copy(v.reals.begin() + 16 * i, v.reals.begin() + 16 * i + 16, out[i].m.begin());
  return out;
}

// Joint transform from translation, rotation (imaginary part first, real part last) and scale:
// scale, then rotate, then translate (row vectors).
Matrix4d Trs(const double* t, const double* q, const double* s) {
  Matrix4d m = Matrix4d::FromUnitQuaternion(gf::Quatd(q[3], q[0], q[1], q[2]));
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) m.m[r * 4 + c] *= s[r];
  }
  m.m[12] = t[0];
  m.m[13] = t[1];
  m.m[14] = t[2];
  return m;
}

// Parent joint index of each joint path ("a/b" -> index of "a"), -1 for roots.
std::vector<int> JointParents(const std::vector<std::string>& joints) {
  std::map<std::string, int> index;
  for (std::size_t i = 0; i < joints.size(); ++i) index[joints[i]] = static_cast<int>(i);
  std::vector<int> out(joints.size(), -1);
  for (std::size_t i = 0; i < joints.size(); ++i) {
    for (std::string p = joints[i]; ;) {
      const std::size_t s = p.rfind('/');
      if (s == std::string::npos) break;
      p = p.substr(0, s);
      auto it = index.find(p);
      if (it != index.end()) {
        out[i] = it->second;
        break;
      }
    }
  }
  return out;
}

std::string FirstTarget(const ComposedStage& stage, const std::string& rel) {
  if (stage.PropertyKind(rel) != "relationship") return {};
  const auto t = stage.ResolveTargets(rel, "targetPaths");
  return t.empty() ? std::string() : t[0];
}

// The closest prim at or above \p prim_path (stopping above the SkelRoot) that authors
// \p property, or empty.
std::string Inherited(const ComposedStage& stage, const std::string& prim_path, const std::string& property) {
  for (std::string p = prim_path; p != "/"; p = Parent(p)) {
    // Binding properties only count on prims with SkelBindingAPI applied, as in OpenUSD.
    if (!stage.PropertyKind(p + "." + property).empty() && stage.HasAPI(p, "SkelBindingAPI")) return p + "." + property;
    if (stage.IsA(p, "SkelRoot")) break;
  }
  return {};
}

bool UnderSkelRoot(const ComposedStage& stage, const std::string& prim_path) {
  for (std::string p = prim_path; p != "/"; p = Parent(p)) {
    if (stage.IsA(p, "SkelRoot")) return true;
  }
  return false;
}


// ---- dual quaternion skinning helpers (quaternions as {w, x, y, z}) ----

using Q = std::array<double, 4>;

Q QMul(const Q& a, const Q& b) {
  return {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
          a[0] * b[1] + b[0] * a[1] + a[2] * b[3] - a[3] * b[2],
          a[0] * b[2] + b[0] * a[2] + a[3] * b[1] - a[1] * b[3],
          a[0] * b[3] + b[0] * a[3] + a[1] * b[2] - a[2] * b[1]};
}

using M3 = std::array<double, 9>;

M3 M3Mul(const M3& a, const M3& b) {
  M3 r{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
  return r;
}

M3 M3Transpose(const M3& a) { return {a[0], a[3], a[6], a[1], a[4], a[7], a[2], a[5], a[8]}; }

bool M3InverseTranspose(const M3& a, M3* out) {
  const double c00 = a[4] * a[8] - a[5] * a[7], c01 = a[5] * a[6] - a[3] * a[8], c02 = a[3] * a[7] - a[4] * a[6];
  const double det = a[0] * c00 + a[1] * c01 + a[2] * c02;
  if (std::fabs(det) < 1e-300) return false;
  const double c10 = a[2] * a[7] - a[1] * a[8], c11 = a[0] * a[8] - a[2] * a[6], c12 = a[1] * a[6] - a[0] * a[7];
  const double c20 = a[1] * a[5] - a[2] * a[4], c21 = a[2] * a[3] - a[0] * a[5], c22 = a[0] * a[4] - a[1] * a[3];
  // inverse = adjugate / det, adjugate = transpose of cofactors; so inverse-transpose = cofactors / det.
  *out = {c00 / det, c01 / det, c02 / det, c10 / det, c11 / det, c12 / det, c20 / det, c21 / det, c22 / det};
  return true;
}

// Rotation part of a 3x3 matrix by polar decomposition (A = S R, S symmetric).
M3 PolarRotation(const M3& a) {
  M3 r = a;
  for (int it = 0; it < 100; ++it) {
    M3 inv_t;
    if (!M3InverseTranspose(r, &inv_t)) break;
    M3 next;
    double diff = 0;
    for (int i = 0; i < 9; ++i) {
      next[i] = 0.5 * (r[i] + inv_t[i]);
      diff = std::max(diff, std::fabs(next[i] - r[i]));
    }
    r = next;
    if (diff < 1e-15) break;
  }
  return r;
}

// Unit quaternion of a rotation matrix (row vectors: v' = v M).
Q QuatFromMatrix(const M3& m) {
  const double tr = m[0] + m[4] + m[8];
  Q q;
  if (tr > 0) {
    const double s = std::sqrt(tr + 1.0) * 2;
    q = {0.25 * s, (m[5] - m[7]) / s, (m[6] - m[2]) / s, (m[1] - m[3]) / s};
  } else if (m[0] > m[4] && m[0] > m[8]) {
    const double s = std::sqrt(1.0 + m[0] - m[4] - m[8]) * 2;
    q = {(m[5] - m[7]) / s, 0.25 * s, (m[1] + m[3]) / s, (m[2] + m[6]) / s};
  } else if (m[4] > m[8]) {
    const double s = std::sqrt(1.0 + m[4] - m[0] - m[8]) * 2;
    q = {(m[6] - m[2]) / s, (m[1] + m[3]) / s, 0.25 * s, (m[5] + m[7]) / s};
  } else {
    const double s = std::sqrt(1.0 + m[8] - m[0] - m[4]) * 2;
    q = {(m[1] - m[3]) / s, (m[2] + m[6]) / s, (m[5] + m[7]) / s, 0.25 * s};
  }
  return q;
}

// A skinning transform split for dual quaternion skinning: scale / shear (applied first, blended
// linearly), then the rotation and translation as a unit dual quaternion.
struct DualXform {
  M3 scale_shear;
  Q real;
  Q dual;
};

DualXform SplitForDqs(const Matrix4d& m) {
  const M3 a{m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9], m.m[10]};
  const M3 r = PolarRotation(a);
  DualXform d;
  d.scale_shear = M3Mul(a, M3Transpose(r));
  d.real = QuatFromMatrix(r);
  const Q t{0, m.m[12], m.m[13], m.m[14]};
  d.dual = QMul(t, d.real);
  for (double& x : d.dual) x *= 0.5;
  return d;
}
}  // namespace

bool ComputeSkeletonPose(const ComposedStage& stage, const std::string& skel, double time, SkeletonPose* out,
                         std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  if (!stage.GetPrim(skel) || !stage.IsA(skel, "Skeleton")) return fail(skel + " is not a Skeleton");
  Value v;
  if (!Get(stage, skel + ".joints", time, &v) || v.strings.empty()) return fail(skel + " has no joints");
  out->joints = v.strings;
  const std::size_t n = out->joints.size();
  std::vector<Matrix4d> rest, bind;
  if (Get(stage, skel + ".restTransforms", time, &v)) rest = Matrices(v);
  if (Get(stage, skel + ".bindTransforms", time, &v)) bind = Matrices(v);
  if (rest.size() != n) rest.clear();
  if (bind.size() != n) bind.clear();

  out->local.assign(n, Matrix4d::Identity());
  std::vector<bool> set(n, false);
  if (!rest.empty()) {
    out->local = rest;
    set.assign(n, true);
  }
  const std::string anim = FirstTarget(stage, skel + ".skel:animationSource");
  if (!anim.empty() && stage.GetPrim(anim) && stage.IsA(anim, "SkelAnimation")) {
    Value aj, t, r, s;
    if (Get(stage, anim + ".joints", time, &aj) && Get(stage, anim + ".translations", time, &t) &&
        Get(stage, anim + ".rotations", time, &r) && Get(stage, anim + ".scales", time, &s)) {
      const std::size_t m = aj.strings.size();
      if (t.reals.size() == 3 * m && r.reals.size() == 4 * m && s.reals.size() == 3 * m) {
        std::map<std::string, std::size_t> index;
        for (std::size_t i = 0; i < n; ++i) index[out->joints[i]] = i;
        for (std::size_t k = 0; k < m; ++k) {
          auto it = index.find(aj.strings[k]);
          if (it == index.end()) continue;
          out->local[it->second] = Trs(&t.reals[3 * k], &r.reals[4 * k], &s.reals[3 * k]);
          set[it->second] = true;
        }
      }
    }
  }
  for (std::size_t i = 0; i < n; ++i) {
    if (!set[i]) return fail(skel + ": joint " + out->joints[i] + " has no rest or animated transform");
  }
  const std::vector<int> parent = JointParents(out->joints);
  out->skel.assign(n, Matrix4d::Identity());
  for (std::size_t i = 0; i < n; ++i) {
    out->skel[i] = parent[i] < 0 ? out->local[i] : Mul(out->local[i], out->skel[parent[i]]);
  }
  out->skinning.assign(n, Matrix4d::Identity());
  for (std::size_t i = 0; i < n; ++i) {
    out->skinning[i] = bind.empty() ? out->skel[i] : Mul(Inverse(bind[i]), out->skel[i]);
  }
  return true;
}

std::string BoundSkeleton(const ComposedStage& stage, const std::string& prim_path) {
  if (!UnderSkelRoot(stage, prim_path)) return {};
  const std::string rel = Inherited(stage, prim_path, "skel:skeleton");
  return rel.empty() ? std::string() : FirstTarget(stage, rel);
}

bool IsSkinningTarget(const ComposedStage& stage, const std::string& prim_path) {
  if (!stage.GetPrim(prim_path) || !stage.IsA(prim_path, "Boundable") || stage.IsA(prim_path, "Skeleton") ||
      stage.IsA(prim_path, "SkelRoot")) {
    return false;
  }
  // Like OpenUSD, the first boundable prim below the SkelRoot on each path is the skinned prim;
  // nothing below it is skinned on its own.
  for (std::string p = Parent(prim_path); p != "/"; p = Parent(p)) {
    if (stage.IsA(p, "SkelRoot")) break;
    if (stage.IsA(p, "Boundable")) return false;
  }
  return !BoundSkeleton(stage, prim_path).empty();
}

namespace {

// A skel primvar of \p prim: its own, or the closest constant one on an ancestor inside the
// SkelRoot (primvar inheritance). \p owner receives the attribute path.
bool SkelPrimvar(const ComposedStage& stage, const std::string& prim, const std::string& name, double time, Value* v,
                 std::string* owner) {
  for (std::string p = prim; p != "/"; p = Parent(p)) {
    const std::string attr = p + "." + name;
    if (stage.PropertyKind(attr) == "attribute" && stage.HasAPI(p, "SkelBindingAPI") && stage.ResolveAtTime(attr, time, v)) {
      Value interp;
      const bool constant = !stage.ResolveField(attr, "interpolation", &interp) || interp.strings.empty() ||
                            interp.strings[0] == "constant";
      if (p == prim || constant) {
        if (owner) *owner = attr;
        return true;
      }
    }
    if (stage.IsA(p, "SkelRoot")) break;
  }
  return false;
}

// Everything needed to skin one prim at one time.
struct Rig {
  std::string skel;
  SkeletonPose pose;
  Value ji, jw;
  int element = 1;
  bool constant = false;
  std::vector<int> map;
  Matrix4d geom_bind = Matrix4d::Identity();
  bool dqs = false;
  std::vector<DualXform> dual;
  bool any_scale = false;
  Matrix4d to_local = Matrix4d::Identity();  // skeleton space to the prim's space
};

bool LoadRig(const ComposedStage& stage, const std::string& prim, double time, std::size_t np, bool check_count,
             Rig* rig, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  if (!IsSkinningTarget(stage, prim)) return fail(prim + " is not skinned");
  rig->skel = BoundSkeleton(stage, prim);
  if (!ComputeSkeletonPose(stage, rig->skel, time, &rig->pose, err)) return false;
  std::string ji_attr, jw_attr;
  if (!SkelPrimvar(stage, prim, "primvars:skel:jointIndices", time, &rig->ji, &ji_attr) ||
      !SkelPrimvar(stage, prim, "primvars:skel:jointWeights", time, &rig->jw, &jw_attr) ||
      rig->ji.ints.size() != rig->jw.reals.size() || rig->ji.ints.empty()) {
    return fail(prim + " has no joint influences");
  }
  Value es, interp;
  if (stage.ResolveField(ji_attr, "elementSize", &es) && !es.ints.empty()) rig->element = static_cast<int>(es.ints[0]);
  rig->constant = !stage.ResolveField(ji_attr, "interpolation", &interp) || interp.strings.empty() ||
                  interp.strings[0] == "constant";
  const std::size_t n = rig->ji.ints.size();
  if (rig->element < 1 || n % rig->element || (rig->constant && n != static_cast<std::size_t>(rig->element)) ||
      (!rig->constant && check_count && n != np * rig->element)) {
    return fail(prim + ": joint influences do not match the points");
  }
  if (!rig->constant && !check_count) return fail(prim + ": joint influences vary per point");
  const std::size_t nj = rig->pose.joints.size();
  rig->map.resize(nj);
  for (std::size_t i = 0; i < nj; ++i) rig->map[i] = static_cast<int>(i);
  Value v;
  const std::string jrel = Inherited(stage, prim, "skel:joints");
  if (!jrel.empty() && Get(stage, jrel, time, &v)) {
    std::map<std::string, int> index;
    for (std::size_t i = 0; i < nj; ++i) index[rig->pose.joints[i]] = static_cast<int>(i);
    rig->map.assign(v.strings.size(), -1);
    for (std::size_t i = 0; i < v.strings.size(); ++i) {
      auto it = index.find(v.strings[i]);
      if (it != index.end()) rig->map[i] = it->second;
    }
  }
  if (SkelPrimvar(stage, prim, "primvars:skel:geomBindTransform", time, &v, nullptr) && v.reals.size() == 16) {
    std::copy(v.reals.begin(), v.reals.end(), rig->geom_bind.m.begin());
  }
  rig->dqs = SkelPrimvar(stage, prim, "primvars:skel:skinningMethod", time, &v, nullptr) && !v.strings.empty() &&
             v.strings[0] == "dualQuaternion";
  if (rig->dqs) {
    for (const auto& m : rig->pose.skinning) rig->dual.push_back(SplitForDqs(m));
  }
  // Like OpenUSD, the scale / shear step only runs when some joint's transform has one.
  // Only the joints the prim uses (after skel:joints remapping) count.
  for (int j : rig->map) {
    if (j < 0 || !rig->dqs) continue;
    const DualXform& d = rig->dual[j];
    for (int c = 0; c < 9; ++c) rig->any_scale |= std::fabs(d.scale_shear[c] - (c % 4 == 0 ? 1.0 : 0.0)) > 1e-6;
  }
  rig->to_local = Mul(ComputeLocalToWorldTransform(stage, rig->skel, time),
                      Inverse(ComputeLocalToWorldTransform(stage, prim, time)));
  return true;
}

// The influences of influence set \p set (a point, or 0 for constant influences).
template <typename F>
void ForInfluences(const Rig& rig, std::size_t set, F&& f) {
  const std::size_t base = rig.constant ? 0 : set * rig.element;
  for (int k = 0; k < rig.element; ++k) {
    const long long j = rig.ji.ints[base + k];
    const double w = rig.jw.reals[base + k];
    if (w == 0 || j < 0 || static_cast<std::size_t>(j) >= rig.map.size() || rig.map[j] < 0) continue;
    f(rig.map[j], w);
  }
}

// Blended dual quaternion skinning of one influence set: scale/shear, then a unit dual quaternion.
// False when no influence is usable.
bool BlendDual(const Rig& rig, std::size_t set, M3* ss, Q* real, Q* du) {
  *ss = {};
  *real = {};
  *du = {};
  const Q* first = nullptr;
  double best = 0;
  // Rotations are kept in the hemisphere of the influence with the largest weight.
  ForInfluences(rig, set, [&](int j, double w) {
    if (!first || w > best) {
      first = &rig.dual[j].real;
      best = w;
    }
  });
  if (!first) return false;
  ForInfluences(rig, set, [&](int j, double w) {
    const DualXform& d = rig.dual[j];
    const double dot = d.real[0] * (*first)[0] + d.real[1] * (*first)[1] + d.real[2] * (*first)[2] + d.real[3] * (*first)[3];
    const double sw = dot < 0 ? -w : w;
    for (int c = 0; c < 9; ++c) (*ss)[c] += w * d.scale_shear[c];
    for (int c = 0; c < 4; ++c) {
      (*real)[c] += sw * d.real[c];
      (*du)[c] += sw * d.dual[c];
    }
  });
  const double len = std::sqrt((*real)[0] * (*real)[0] + (*real)[1] * (*real)[1] + (*real)[2] * (*real)[2] +
                               (*real)[3] * (*real)[3]);
  if (len == 0) return false;
  for (int c = 0; c < 4; ++c) {
    (*real)[c] /= len;
    (*du)[c] /= len;
  }
  // Like OpenUSD, the scale / shear step only runs when some joint has one, except for rigid
  // (constant influence) skinning, where it always runs and so carries the weights' sum.
  if (!rig.any_scale && !rig.constant) *ss = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  return true;
}

using V3 = std::array<double, 3>;

V3 XformPoint(const Matrix4d& mat, const V3& p) {
  const double* m = mat.m.data();
  return {p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12], p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
          p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14]};
}

V3 XformVec3(const M3& m, const V3& p) {
  return {p[0] * m[0] + p[1] * m[3] + p[2] * m[6], p[0] * m[1] + p[1] * m[4] + p[2] * m[7],
          p[0] * m[2] + p[1] * m[5] + p[2] * m[8]};
}

M3 Upper3(const Matrix4d& m) { return {m.m[0], m.m[1], m.m[2], m.m[4], m.m[5], m.m[6], m.m[8], m.m[9], m.m[10]}; }

M3 NormalMatrix(const Matrix4d& m) {
  M3 out{1, 0, 0, 0, 1, 0, 0, 0, 1};
  M3InverseTranspose(Upper3(m), &out);
  return out;
}

V3 Rotate(const Q& q, const V3& v) {
  const Q conj{q[0], -q[1], -q[2], -q[3]};
  const Q r = QMul(QMul(q, Q{0, v[0], v[1], v[2]}), conj);
  return {r[1], r[2], r[3]};
}

V3 Normalized(const V3& v) {
  const double len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  return len > 0 ? V3{v[0] / len, v[1] / len, v[2] / len} : v;
}

// A point (after geomBindTransform) skinned by influence set \p set, in skeleton space.
V3 SkinPoint(const Rig& rig, std::size_t set, const V3& bound) {
  if (rig.dqs) {
    M3 ss;
    Q real, du;
    if (!BlendDual(rig, set, &ss, &real, &du)) return {0, 0, 0};
    const V3 r = Rotate(real, XformVec3(ss, bound));
    const Q conj{real[0], -real[1], -real[2], -real[3]};
    const Q tq = QMul(du, conj);
    return {r[0] + 2 * tq[1], r[1] + 2 * tq[2], r[2] + 2 * tq[3]};
  }
  V3 acc{0, 0, 0};
  ForInfluences(rig, set, [&](int j, double w) {
    const V3 p = XformPoint(rig.pose.skinning[j], bound);
    for (int c = 0; c < 3; ++c) acc[c] += w * p[c];
  });
  return acc;
}

// A normal (after geomBindTransform) skinned by influence set \p set, in skeleton space.
V3 SkinNormal(const Rig& rig, std::size_t set, const V3& bound) {
  if (rig.dqs) {
    // Dual quaternion skinning of the joints' normal matrices: the blended rotation, after the
    // weighted sum of each joint's inverse-transposed scale / shear.
    M3 ss;
    Q real, du;
    if (!BlendDual(rig, set, &ss, &real, &du)) return {0, 0, 0};
    M3 acc{};
    ForInfluences(rig, set, [&](int j, double w) {
      M3 it{1, 0, 0, 0, 1, 0, 0, 0, 1};
      if (rig.any_scale) M3InverseTranspose(rig.dual[j].scale_shear, &it);
      for (int c = 0; c < 9; ++c) acc[c] += w * it[c];
    });
    return Rotate(real, XformVec3(acc, bound));
  }
  V3 acc{0, 0, 0};
  ForInfluences(rig, set, [&](int j, double w) {
    const V3 n = XformVec3(NormalMatrix(rig.pose.skinning[j]), bound);
    for (int c = 0; c < 3; ++c) acc[c] += w * n[c];
  });
  return acc;
}

}  // namespace

bool ComputeSkinnedPoints(const ComposedStage& stage, const std::string& prim, double time,
                          std::vector<std::array<double, 3>>* out, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  if (!stage.GetPrim(prim) || !stage.IsA(prim, "PointBased")) return fail(prim + " is not point based");
  Value v;
  if (!Get(stage, prim + ".points", time, &v)) return fail(prim + " has no points");
  const std::size_t np = v.reals.size() / 3;
  std::vector<std::array<double, 3>> pts(np);
  for (std::size_t i = 0; i < np; ++i) pts[i] = {v.reals[3 * i], v.reals[3 * i + 1], v.reals[3 * i + 2]};

  Rig rig;
  if (!LoadRig(stage, prim, time, np, true, &rig, err)) return false;

  // Blend shapes, before skinning: weights come from the skeleton's animation by name.
  const std::string anim = FirstTarget(stage, rig.skel + ".skel:animationSource");
  Value names, aw, an;
  if (!anim.empty() && stage.HasAPI(prim, "SkelBindingAPI") && Get(stage, prim + ".skel:blendShapes", time, &names) &&
      Get(stage, anim + ".blendShapes", time, &an) && Get(stage, anim + ".blendShapeWeights", time, &aw) &&
      an.strings.size() == aw.reals.size()) {
    const auto targets = stage.PropertyKind(prim + ".skel:blendShapeTargets") == "relationship"
                             ? stage.ResolveTargets(prim + ".skel:blendShapeTargets", "targetPaths")
                             : std::vector<std::string>();
    for (std::size_t s = 0; s < names.strings.size() && s < targets.size(); ++s) {
      double w = 0;
      bool found = false;
      for (std::size_t k = 0; k < an.strings.size(); ++k) {
        if (an.strings[k] == names.strings[s]) {
          w = aw.reals[k];
          found = true;
        }
      }
      if (!found || w == 0) continue;
      Value off, idx;
      if (!Get(stage, targets[s] + ".offsets", time, &off)) continue;
      const bool sparse = Get(stage, targets[s] + ".pointIndices", time, &idx) && !idx.ints.empty();
      const std::size_t no = off.reals.size() / 3;
      // Shapes by weight: the rest shape at 0, the primary offsets at 1, and the inbetweens
      // ("inbetweens:<name>" with a "weight" metadata) wherever they are. The weight picks the
      // two neighbouring shapes (the outermost pair outside their range) and blends them.
      std::vector<std::pair<double, const std::vector<double>*>> shapes;
      static const std::vector<double> kZero;
      shapes.push_back({0.0, &kZero});
      shapes.push_back({1.0, &off.reals});
      std::vector<Value> inb;
      inb.reserve(16);
      const ComposedPrim* bp = stage.GetPrim(targets[s]);
      for (const auto& prop : bp ? bp->properties : std::vector<std::string>()) {
        if (prop.compare(0, 11, "inbetweens:") != 0 || inb.size() == inb.capacity()) continue;
        Value iv, wv;
        if (!stage.ResolveField(targets[s] + "." + prop, "weight", &wv) || wv.reals.empty()) continue;
        if (!Get(stage, targets[s] + "." + prop, time, &iv) || iv.reals.size() != off.reals.size()) continue;
        if (wv.reals[0] == 0 || wv.reals[0] == 1) continue;
        inb.push_back(std::move(iv));
        shapes.push_back({wv.reals[0], &inb.back().reals});
      }
      std::stable_sort(shapes.begin(), shapes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      std::size_t hi = 1;
      while (hi + 1 < shapes.size() && shapes[hi].first < w) ++hi;
      const auto& a = shapes[hi - 1];
      const auto& b = shapes[hi];
      const double f = (w - a.first) / (b.first - a.first);
      for (std::size_t k = 0; k < no; ++k) {
        const long long p = sparse ? (k < idx.ints.size() ? idx.ints[k] : -1) : static_cast<long long>(k);
        if (p < 0 || static_cast<std::size_t>(p) >= np) continue;
        for (int c = 0; c < 3; ++c) {
          const double oa = a.second->empty() ? 0 : (*a.second)[3 * k + c];
          const double ob = b.second->empty() ? 0 : (*b.second)[3 * k + c];
          pts[p][c] += oa + f * (ob - oa);
        }
      }
    }
  }

  // Linear blend or dual quaternion skinning in skeleton space, then into the prim's own space.
  for (std::size_t i = 0; i < np; ++i) {
    pts[i] = XformPoint(rig.to_local, SkinPoint(rig, i, XformPoint(rig.geom_bind, pts[i])));
  }
  *out = std::move(pts);
  return true;
}

bool ComputeSkinnedNormals(const ComposedStage& stage, const std::string& prim, double time,
                           std::vector<std::array<double, 3>>* out, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  if (!stage.GetPrim(prim) || !stage.IsA(prim, "PointBased")) return fail(prim + " is not point based");
  Value v, n;
  if (!Get(stage, prim + ".points", time, &v)) return fail(prim + " has no points");
  const std::size_t np = v.reals.size() / 3;
  if (!stage.ResolveAtTime(prim + ".normals", time, &n) || n.reals.empty()) return fail(prim + " has no normals");
  Rig rig;
  if (!LoadRig(stage, prim, time, np, true, &rig, err)) return false;
  // Which influence set each normal uses: per point for vertex and varying normals, through the
  // face vertex indices for faceVarying ones. Other interpolations only work with constant influences.
  Value interp;
  const std::string mode =
      stage.ResolveField(prim + ".normals", "interpolation", &interp) && !interp.strings.empty() ? interp.strings[0]
                                                                                                 : "vertex";
  const std::size_t nn = n.reals.size() / 3;
  std::vector<std::size_t> set(nn, 0);
  if (!rig.constant) {
    if (mode == "vertex" || mode == "varying") {
      if (nn != np) return fail(prim + ": normals do not match the points");
      for (std::size_t i = 0; i < nn; ++i) set[i] = i;
    } else if (mode == "faceVarying") {
      Value fvi;
      if (!Get(stage, prim + ".faceVertexIndices", time, &fvi) || fvi.ints.size() != nn) {
        return fail(prim + ": faceVarying normals do not match the face vertex indices");
      }
      for (std::size_t i = 0; i < nn; ++i) {
        if (fvi.ints[i] < 0 || static_cast<std::size_t>(fvi.ints[i]) >= np) return fail(prim + ": bad face vertex index");
        set[i] = static_cast<std::size_t>(fvi.ints[i]);
      }
    } else {
      return fail(prim + ": " + mode + " normals need constant joint influences");
    }
  }
  const M3 geom = NormalMatrix(rig.geom_bind);
  const M3 local = NormalMatrix(rig.to_local);
  out->resize(nn);
  if (rig.constant) {
    // Rigid skinning: the normals follow the skinned transform, like the bake that moves the prim.
    Matrix4d world;
    if (!ComputeSkinnedTransform(stage, prim, time, &world, err)) return false;
    const M3 m = NormalMatrix(Mul(world, Inverse(ComputeLocalToWorldTransform(stage, prim, time))));
    for (std::size_t i = 0; i < nn; ++i) {
      (*out)[i] = Normalized(XformVec3(m, {n.reals[3 * i], n.reals[3 * i + 1], n.reals[3 * i + 2]}));
    }
    return true;
  }
  for (std::size_t i = 0; i < nn; ++i) {
    const V3 in{n.reals[3 * i], n.reals[3 * i + 1], n.reals[3 * i + 2]};
    (*out)[i] = Normalized(XformVec3(local, Normalized(SkinNormal(rig, set[i], XformVec3(geom, in)))));
  }
  return true;
}

bool ComputeSkinnedExtent(const ComposedStage& stage, const std::string& prim, double time,
                          std::array<double, 3>* min, std::array<double, 3>* max, std::string* err) {
  std::vector<std::array<double, 3>> pts;
  if (!ComputeSkinnedPoints(stage, prim, time, &pts, err)) return false;
  if (pts.empty()) {
    if (err) *err = prim + " has no points";
    return false;
  }
  // Widths pad the box as in UsdGeom: per point for Points, the widest for curves.
  std::vector<double> pad(pts.size(), 0.0);
  Value w, tn;
  const bool has_w = stage.ResolveAtTime(prim + ".widths", time, &w) && !w.reals.empty();
  if (stage.IsA(prim, "Points") && has_w && w.reals.size() == pts.size()) {
    for (std::size_t i = 0; i < pts.size(); ++i) pad[i] = w.reals[i] * 0.5;
  } else if (stage.IsA(prim, "Curves") && has_w) {
    std::fill(pad.begin(), pad.end(), *std::max_element(w.reals.begin(), w.reals.end()) * 0.5);
  }
  *min = {HUGE_VAL, HUGE_VAL, HUGE_VAL};
  *max = {-HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
  for (std::size_t i = 0; i < pts.size(); ++i) {
    for (int k = 0; k < 3; ++k) {
      (*min)[k] = std::min((*min)[k], pts[i][k] - pad[i]);
      (*max)[k] = std::max((*max)[k], pts[i][k] + pad[i]);
    }
  }
  return true;
}

bool ComputeSkinnedTransform(const ComposedStage& stage, const std::string& prim, double time, Matrix4d* out,
                             std::string* err) {
  Rig rig;
  if (!LoadRig(stage, prim, time, 0, false, &rig, err)) return false;
  Matrix4d skinned = Matrix4d::Identity();
  if (rig.dqs) {
    M3 ss;
    Q real, du;
    if (!BlendDual(rig, 0, &ss, &real, &du)) {
      if (err) *err = prim + " has no usable joint influences";
      return false;
    }
    const Matrix4d rot = Matrix4d::FromUnitQuaternion(gf::Quatd(real[0], real[1], real[2], real[3]));
    const M3 r = Upper3(rot);
    const M3 m = M3Mul(ss, r);
    const Q conj{real[0], -real[1], -real[2], -real[3]};
    const Q tq = QMul(du, conj);
    skinned.m = {m[0], m[1], m[2], 0, m[3], m[4], m[5], 0, m[6], m[7], m[8], 0, 2 * tq[1], 2 * tq[2], 2 * tq[3], 1};
  } else {
    skinned.m.fill(0);
    ForInfluences(rig, 0, [&](int j, double w) {
      for (int c = 0; c < 16; ++c) skinned.m[c] += w * rig.pose.skinning[j].m[c];
    });
    // The blend keeps an affine matrix whatever the weights add up to.
    skinned.m[3] = skinned.m[7] = skinned.m[11] = 0;
    skinned.m[15] = 1;
  }
  *out = Mul(Mul(rig.geom_bind, skinned), ComputeLocalToWorldTransform(stage, rig.skel, time));
  return true;
}

namespace {
std::string Num(double d) {
  if (d == 0) return "0";
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.9g", d);
  return buf;
}
std::string TimeKey(double t) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%g", t);
  return buf;
}
}  // namespace

namespace {
std::string Vecs(const std::vector<std::array<double, 3>>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    s += (i ? ",[" : "[") + Num(v[i][0]) + "," + Num(v[i][1]) + "," + Num(v[i][2]) + "]";
  }
  return s + "]";
}
}  // namespace

std::string SkinnedPrimToJson(const ComposedStage& stage, const std::string& prim, double t) {
  if (!IsSkinningTarget(stage, prim)) return {};
  std::string out;
  auto add = [&](const char* key, const std::string& v) { out += std::string(out.empty() ? "" : ",") + "\"" + key + "\":" + v; };
  std::vector<std::array<double, 3>> v;
  if (ComputeSkinnedPoints(stage, prim, t, &v)) add("points", Vecs(v));
  if (ComputeSkinnedNormals(stage, prim, t, &v)) add("normals", Vecs(v));
  std::array<double, 3> lo, hi;
  if (ComputeSkinnedExtent(stage, prim, t, &lo, &hi)) add("extent", Vecs({lo, hi}));
  Matrix4d m;
  if (ComputeSkinnedTransform(stage, prim, t, &m)) {
    std::string s = "[";
    for (int k = 0; k < 16; ++k) s += (k ? "," : "") + Num(m.m[k]);
    add("transform", s + "]");
  }
  return "{" + out + "}";
}

std::string SkelToJson(const ComposedStage& stage, const std::vector<double>& times) {
  std::string sk = "\"skeletons\":[", pr = "\"prims\":[";
  bool fs = true, fp = true;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || p.path.compare(0, 12, "/__Prototype") == 0) continue;
    if (stage.IsA(p.path, "Skeleton")) {
      std::string rec = "{\"path\":\"" + p.path + "\",\"skel\":{";
      bool any = false;
      for (std::size_t ti = 0; ti < times.size(); ++ti) {
        SkeletonPose pose;
        if (!ComputeSkeletonPose(stage, p.path, times[ti], &pose)) continue;
        rec += std::string(any ? "," : "") + "\"" + TimeKey(times[ti]) + "\":[";
        any = true;
        for (std::size_t j = 0; j < pose.skel.size(); ++j) {
          rec += j ? ",[" : "[";
          for (int k = 0; k < 16; ++k) rec += (k ? "," : "") + Num(pose.skel[j].m[k]);
          rec += "]";
        }
        rec += "]";
      }
      sk += (fs ? "" : ",\n") + rec + "}}";
      fs = false;
    } else if (IsSkinningTarget(stage, p.path)) {
      const auto vecs = Vecs;
      std::string pts_j, nrm_j, ext_j, xf_j;
      for (double t : times) {
        const std::string key = "\"" + TimeKey(t) + "\":";
        std::vector<std::array<double, 3>> v;
        if (ComputeSkinnedPoints(stage, p.path, t, &v)) pts_j += (pts_j.empty() ? "" : ",") + key + vecs(v);
        if (ComputeSkinnedNormals(stage, p.path, t, &v)) nrm_j += (nrm_j.empty() ? "" : ",") + key + vecs(v);
        std::array<double, 3> lo, hi;
        if (ComputeSkinnedExtent(stage, p.path, t, &lo, &hi)) ext_j += (ext_j.empty() ? "" : ",") + key + vecs({lo, hi});
        Matrix4d m;
        if (ComputeSkinnedTransform(stage, p.path, t, &m)) {
          xf_j += (xf_j.empty() ? "" : ",") + key + "[";
          for (int k = 0; k < 16; ++k) xf_j += (k ? "," : "") + Num(m.m[k]);
          xf_j += "]";
        }
      }
      pr += (fp ? "" : ",\n") + std::string("{\"path\":\"") + p.path + "\",\"points\":{" + pts_j + "},\"normals\":{" +
            nrm_j + "},\"extent\":{" + ext_j + "},\"transform\":{" + xf_j + "}}";
      fp = false;
    }
  }
  return "{" + sk + "],\n" + pr + "]}";
}

}  // namespace freeusd::compose
