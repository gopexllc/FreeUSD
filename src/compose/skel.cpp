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
    if (!stage.PropertyKind(p + "." + property).empty()) return p + "." + property;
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

bool ComputeSkinnedPoints(const ComposedStage& stage, const std::string& prim, double time,
                          std::vector<std::array<double, 3>>* out, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  if (!stage.GetPrim(prim) || !stage.IsA(prim, "PointBased")) return fail(prim + " is not point based");
  const std::string skel = BoundSkeleton(stage, prim);
  if (skel.empty()) return fail(prim + " has no skeleton");
  Value v;
  if (!Get(stage, prim + ".points", time, &v)) return fail(prim + " has no points");
  const std::size_t np = v.reals.size() / 3;
  std::vector<std::array<double, 3>> pts(np);
  for (std::size_t i = 0; i < np; ++i) pts[i] = {v.reals[3 * i], v.reals[3 * i + 1], v.reals[3 * i + 2]};

  SkeletonPose pose;
  if (!ComputeSkeletonPose(stage, skel, time, &pose, err)) return false;

  // Blend shapes, before skinning: weights come from the skeleton's animation by name.
  const std::string anim = FirstTarget(stage, skel + ".skel:animationSource");
  Value names, aw, an;
  if (!anim.empty() && Get(stage, prim + ".skel:blendShapes", time, &names) &&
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

  // Joint influences; skel:joints (inherited) maps indices to the skeleton's joint order.
  Value ji, jw;
  if (!Get(stage, prim + ".primvars:skel:jointIndices", time, &ji) ||
      !Get(stage, prim + ".primvars:skel:jointWeights", time, &jw) || ji.ints.size() != jw.reals.size() ||
      ji.ints.empty()) {
    return fail(prim + " has no joint influences");
  }
  Value es, interp;
  int element = 1;
  if (stage.ResolveField(prim + ".primvars:skel:jointIndices", "elementSize", &es) && !es.ints.empty()) {
    element = static_cast<int>(es.ints[0]);
  }
  const bool constant = stage.ResolveField(prim + ".primvars:skel:jointIndices", "interpolation", &interp) &&
                        !interp.strings.empty() && interp.strings[0] == "constant";
  if (element < 1 || ji.ints.size() % element || (!constant && ji.ints.size() != np * element) ||
      (constant && ji.ints.size() != static_cast<std::size_t>(element))) {
    return fail(prim + ": joint influences do not match the points");
  }
  std::vector<int> map(pose.joints.size());
  for (std::size_t i = 0; i < map.size(); ++i) map[i] = static_cast<int>(i);
  const std::string jrel = Inherited(stage, prim, "skel:joints");
  if (!jrel.empty() && Get(stage, jrel, time, &v)) {
    std::map<std::string, int> index;
    for (std::size_t i = 0; i < pose.joints.size(); ++i) index[pose.joints[i]] = static_cast<int>(i);
    map.assign(v.strings.size(), -1);
    for (std::size_t i = 0; i < v.strings.size(); ++i) {
      auto it = index.find(v.strings[i]);
      if (it != index.end()) map[i] = it->second;
    }
  }
  Matrix4d geom_bind = Matrix4d::Identity();
  if (Get(stage, prim + ".primvars:skel:geomBindTransform", time, &v) && v.reals.size() == 16) {
    std::copy(v.reals.begin(), v.reals.end(), geom_bind.m.begin());
  }

  Value method;
  const bool dqs = Get(stage, prim + ".primvars:skel:skinningMethod", time, &method) && !method.strings.empty() &&
                   method.strings[0] == "dualQuaternion";
  std::vector<DualXform> dual;
  if (dqs) {
    for (const auto& m : pose.skinning) dual.push_back(SplitForDqs(m));
  }
  // Like OpenUSD, the scale / shear step only runs when some joint's transform has one.
  bool any_scale = false;
  for (const auto& d : dual) {
    for (int c = 0; c < 9; ++c) any_scale |= std::fabs(d.scale_shear[c] - (c % 4 == 0 ? 1.0 : 0.0)) > 1e-6;
  }

  // Linear blend or dual quaternion skinning in skeleton space.
  for (std::size_t i = 0; dqs && i < np; ++i) {
    const double x = pts[i][0], y = pts[i][1], z = pts[i][2];
    const double* g = geom_bind.m.data();
    const double bx = x * g[0] + y * g[4] + z * g[8] + g[12];
    const double by = x * g[1] + y * g[5] + z * g[9] + g[13];
    const double bz = x * g[2] + y * g[6] + z * g[10] + g[14];
    M3 ss{};
    Q real{}, du{};
    const Q* first = nullptr;
    const std::size_t base = constant ? 0 : i * element;
    // Rotations are kept in the hemisphere of the influence with the largest weight.
    double best = 0;
    for (int k = 0; k < element; ++k) {
      const long long j = ji.ints[base + k];
      const double w = jw.reals[base + k];
      if (w == 0 || j < 0 || static_cast<std::size_t>(j) >= map.size() || map[j] < 0) continue;
      if (!first || w > best) {
        first = &dual[map[j]].real;
        best = w;
      }
    }
    for (int k = 0; k < element; ++k) {
      const long long j = ji.ints[base + k];
      const double w = jw.reals[base + k];
      if (w == 0 || j < 0 || static_cast<std::size_t>(j) >= map.size() || map[j] < 0) continue;
      const DualXform& d = dual[map[j]];
      const double dot = d.real[0] * (*first)[0] + d.real[1] * (*first)[1] + d.real[2] * (*first)[2] + d.real[3] * (*first)[3];
      const double sw = dot < 0 ? -w : w;
      for (int c = 0; c < 9; ++c) ss[c] += w * d.scale_shear[c];
      for (int c = 0; c < 4; ++c) {
        real[c] += sw * d.real[c];
        du[c] += sw * d.dual[c];
      }
    }
    const double len = std::sqrt(real[0] * real[0] + real[1] * real[1] + real[2] * real[2] + real[3] * real[3]);
    if (!first || len == 0) {
      pts[i] = {0, 0, 0};
      continue;
    }
    for (int c = 0; c < 4; ++c) {
      real[c] /= len;
      du[c] /= len;
    }
    if (!any_scale) ss = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const double sx = bx * ss[0] + by * ss[3] + bz * ss[6];
    const double sy = bx * ss[1] + by * ss[4] + bz * ss[7];
    const double sz = bx * ss[2] + by * ss[5] + bz * ss[8];
    const Q conj{real[0], -real[1], -real[2], -real[3]};
    const Q rotated = QMul(QMul(real, Q{0, sx, sy, sz}), conj);
    const Q tq = QMul(du, conj);
    pts[i] = {rotated[1] + 2 * tq[1], rotated[2] + 2 * tq[2], rotated[3] + 2 * tq[3]};
  }
  for (std::size_t i = 0; !dqs && i < np; ++i) {
    const double x = pts[i][0], y = pts[i][1], z = pts[i][2];
    const double* g = geom_bind.m.data();
    const double bx = x * g[0] + y * g[4] + z * g[8] + g[12];
    const double by = x * g[1] + y * g[5] + z * g[9] + g[13];
    const double bz = x * g[2] + y * g[6] + z * g[10] + g[14];
    std::array<double, 3> acc{0, 0, 0};
    const std::size_t base = constant ? 0 : i * element;
    for (int k = 0; k < element; ++k) {
      const long long j = ji.ints[base + k];
      const double w = jw.reals[base + k];
      if (w == 0 || j < 0 || static_cast<std::size_t>(j) >= map.size() || map[j] < 0) continue;
      const double* m = pose.skinning[map[j]].m.data();
      acc[0] += w * (bx * m[0] + by * m[4] + bz * m[8] + m[12]);
      acc[1] += w * (bx * m[1] + by * m[5] + bz * m[9] + m[13]);
      acc[2] += w * (bx * m[2] + by * m[6] + bz * m[10] + m[14]);
    }
    pts[i] = acc;
  }

  // Skeleton space to the prim's own space.
  const Matrix4d to_local =
      Mul(ComputeLocalToWorldTransform(stage, skel, time), Inverse(ComputeLocalToWorldTransform(stage, prim, time)));
  const double* m = to_local.m.data();
  for (auto& p : pts) {
    const double x = p[0], y = p[1], z = p[2];
    p = {x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13],
         x * m[2] + y * m[6] + z * m[10] + m[14]};
  }
  *out = std::move(pts);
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
    } else if (stage.IsA(p.path, "PointBased") && !BoundSkeleton(stage, p.path).empty()) {
      std::string rec = "{\"path\":\"" + p.path + "\",\"points\":{";
      bool any = false;
      for (double t : times) {
        std::vector<std::array<double, 3>> pts;
        if (!ComputeSkinnedPoints(stage, p.path, t, &pts)) continue;
        rec += std::string(any ? "," : "") + "\"" + TimeKey(t) + "\":[";
        any = true;
        for (std::size_t i = 0; i < pts.size(); ++i) {
          rec += (i ? ",[" : "[") + Num(pts[i][0]) + "," + Num(pts[i][1]) + "," + Num(pts[i][2]) + "]";
        }
        rec += "]";
      }
      pr += (fp ? "" : ",\n") + rec + "}}";
      fp = false;
    }
  }
  return "{" + sk + "],\n" + pr + "]}";
}

}  // namespace freeusd::compose
