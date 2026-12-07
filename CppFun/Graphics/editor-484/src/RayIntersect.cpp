// =============================================================================
// Ray intersection and BVH traversal
// =============================================================================
// Split out of BVH.cpp for the same reason Shading.cpp was split out of
// RayTracer.cpp: the unit the linker can swap is a whole translation unit, so
// the student's work has to live in a file of its own. See
// SOLUTION-LIBRARIES.md and ASSIGNMENTS.md.
//
// BVH.cpp keeps everything that stays given -- the AABB bookkeeping, build()'s
// setup, and fillTriangleHit(), which populates a Hit once a triangle has been
// intersected. This file holds the six functions that ARE the assignment:
//
//   AABB::intersect       the slab test
//   intersectTriangle     Moller-Trumbore
//   BVH::buildRecursive   median split on the widest centroid axis
//   BVH::intersect        traversal for the nearest hit
//   BVH::occluded         traversal that stops at the first blocker
//   BVH::transmittance    traversal that accumulates through transparent hits
//
// All six move together on purpose. The three traversals are the same loop with
// three different stopping rules, so leaving any one of them in the repo hands
// over the other two.
//
// A note on why fillTriangleHit is NOT part of this: deciding which normal to
// use for shading and which for sidedness is a genuinely subtle piece of
// Whitted-tracer lore that took a bug hunt to get right, and it belongs to the
// shading assignment's territory rather than to "walk a tree and intersect a
// triangle". Students calling it get a correct Hit the moment their traversal
// finds the right triangle, which keeps the failure they are debugging squarely
// inside their own code.

#include "../include/BVH.h"

// transmittance() asks each hit shape for its transparency, so the full
// definition is needed here - BVH.h only forward-declares Shape.
#include "../include/Shape.h"

#include <algorithm>
#include <cmath>
#include <limits>

// ---------------------------------------------------------------- AABB ----

// References
// https://tavianator.com/2022/ray_box_boundary.html - slab test walkthrough
bool AABB::intersect(const Ray &r, const glm::vec3 &invDir, float tMin,
                     float tMax) const {
  // TODO(bvh): the slab test -- does this ray cross this box
  // For each of the three axes, find where the ray crosses the two planes
  // of that slab, keep the running [tMin, tMax] overlap, and reject as soon
  // as the interval closes. invDir is 1/direction, precomputed by the
  // caller so this stays division-free.
  //
  // Watch the degenerate case: a flat box (a floor, any planar mesh) has
  // zero extent on one axis, so tMin == tMax exactly on that slab.

  for (int i = 0; i < 3; ++i) {
    float const minTest = (mn[i] - r.origin[i]) * invDir[i];
    float const maxTest = (mx[i] - r.origin[i]) * invDir[i];

    // max of possible mins
    tMin = glm::max(glm::min(minTest, tMin), glm::min(maxTest, tMin));
    // min of possible maxs
    tMax = glm::min(glm::max(minTest, tMax), glm::max(maxTest, tMax));
  }

  // box is flat.
  if (glm::abs(tMax - tMin) < 1e-6) { 
    return false;
  }

  // if the max min is greater than the min max, returns false;
  return tMin < tMax;
}

// ------------------------------------------------------------ triangle ----

// References
// https://scratchapixel.com/lessons/3d-basic-rendering/ray-tracing-rendering-a-triangle/moller-trumbore-ray-triangle-intersection.html
//    - triple-product
// Möller Trumbore Ray Triangle Intersection Explained - https://youtu.be/fK1RPmF_zjQ?si=QAS_3CuXFuZP8BEp
//    - Commented Code Reference - https://github.com/matts-dev/OpenGL-4.X-Demos/blob/master/OpenGL4/OpenGL4/src/video_examples/ConcreteClasses/ray_triangle_intersection_video.cpp
//    - cramer rule explanation 
//    - Parameterization of ray and triangle vector
//      O - V0 = -tD + u(V1 - V0) + v(V2 - V0)
//      rayOrigin - triOrigin = -t*rayDirection + u*(edge1) + v*(edge2)
//
bool intersectTriangle(const RayTriangle &tri, const Ray &ray, float tMin,
                       float tMax, float &tOut, float &uOut, float &vOut) {
  // TODO(bvh): Moller-Trumbore ray/triangle intersection
  // Moller-Trumbore. Return false unless the ray meets the triangle's
  // plane within [tMin, tMax] AND lands inside the triangle; on a hit write
  // the distance to tOut and the barycentric coordinates to uOut and vOut.
  //
  // Those barycentrics are not bookkeeping -- fillTriangleHit uses them to
  // interpolate the shading normal and the texture coordinate, so a hit
  // reported with wrong u,v renders as flat shading and smeared textures
  // rather than as a missing triangle.
  //
  // Do NOT cull backfaces: refraction has to hit the far side of a closed
  // mesh from the inside, so a negative determinant is a legitimate hit.

  ///////////////////////////////////////////////////////////////////////////
  // 1. Setup vectors. Check for parallel ray case.
 
  glm::vec3 const edge1 = tri.v1 - tri.v0;
  glm::vec3 const edge2 = tri.v2 - tri.v0;

  // Perform triple-product to find determinant for triangle and ray.
  glm::vec3 const cross_edges = glm::cross(edge2, edge1);
  float const det = glm::dot(cross_edges, ray.direction);

  // parallel ray check. ray is parallel to triangle plane. Possible infinite solutions. 
  float const epsilon = 1e-8;
  if (det < epsilon && det > -epsilon) {
    return false; 
  }

  ///////////////////////////////////////////////////////////////////////////
  // 2. Compute determinant ratios u and v. t = 1 - u - v.

  float const inverseDet = 1 / det;
  glm::vec3 const v0rayOrigin = ray.origin - tri.v0;
  glm::vec3 const cross_inverseRay_triOriginToRayOrigin = glm::cross(-ray.direction, v0rayOrigin); 
 
  // uBary. Perform triple-product to find determinant with regards to -ray.direction and edge1.
  float const uBary = glm::dot(cross_inverseRay_triOriginToRayOrigin, edge1) * inverseDet;
  if (uBary < 0 || uBary > 1) {
    return false; // outside triangle.
  }

  // vBary. Perform triple-product to find determinant with regards to -ray.direction and edge2.
  float const vBary = glm::dot(cross_inverseRay_triOriginToRayOrigin, edge2) * inverseDet;
  if (vBary < 0 || vBary > 1) {
    return false; // outside triangle.
  }

  ///////////////////////////////////////////////////////////////////////////
  // 3. Check for valid t. Check t is within [tMin, tMax]

  // ray intersects outside triangle.
  if (uBary + vBary > 1) {
    return false;
  }

  float const tBary = 1 - uBary - vBary;
  if (tBary <= tMin || tBary >= tMax) {
    return false; // lower than clip distance or greater than far distance. 
  }

  ///////////////////////////////////////////////////////////////////////////
  // 4. Ray has hit triangle. Return hit data.

  tOut = tBary;
  uOut = uBary;
  vOut = vBary;

  return true;
}

// ----------------------------------------------------------------- BVH ----

int BVH::buildRecursive(const std::vector<RayTriangle> &tris, int start,
                        int count, int depth) {
  // TODO(bvh): build one node -- bound it, decide leaf or split, recurse
  // Build the subtree covering indices[start .. start+count) and return the
  // index of the node you created.
  //
  // Push a Node FIRST and remember its index: the recursive calls push
  // their own nodes, so `nodes` reallocates underneath you. Holding a
  // Node& across a recursive call is the classic way to break this.
  //
  // Bound the range, then either stop (a leaf records start and count) or
  // partition it and recurse. std::nth_element on `indices`, keyed on the
  // triangle centroid along the widest axis of the CENTROID bounds, gives
  // a median split in O(n) without sorting.
  //
  // Two stopping rules you need beyond "few enough triangles": a depth cap,
  // and coincident centroids -- an unsplittable set recurses forever
  // because every split puts all the triangles back on one side.
  //
  // Interior nodes must set count = 0; traversal uses count > 0 to mean
  // "leaf".
  //
  // Returning one big leaf (start, count, no recursion) is a legal BVH and
  // renders correctly -- just at brute-force speed. Start there, confirm
  // the image is right, then make it a tree.

  // 1. Build a node
 
  // 1a. Construct AABB. For tri?? Or all tris???
/*  Node n = Node();
  n.box.mn = glm::vec3(INFINITY, INFINITY, INFINITY);
  n.box.mx = glm::vec3(-INFINITY, -INFINITY, -INFINITY);
*/

/*
  // get tri. go through each component of each position vector in tri.
  for (int i = 0; i < tris.size(); ++i) {   // tri index
    for (int c = 0; c < 3; ++c) {           // component index
      for (int v = 0; v < 3; ++v) {         // vector index
        glm::vec3 activeVec;
        switch (v) {
          case 0 : activeVec = tris.at(i).v0;
          case 1 : activeVec = tris.at(i).v1;
          case 2 : activeVec = tris.at(i).v2;
          default : return 0; // INVALID INDEX.
        }

        if (activeVec[c] < n.box.mn[c]) { n.box.mn[c] = activeVec[c]; }
        if (activeVec[c] > n.box.mx[c]) { n.box.mx[c] = activeVec[c]; }
      }
    }
  }

  for (int c = 0; c < 3; ++c) {
    if (n.box.mn[c] > n.box.mx[c]) {
      return false; // INVALID AABB
    }
  }
*/
  // -  AABB
  // -  if leaf node, assign start. But what is it? It's the tri's index? probably
  // -  if internal node, count = 0. what is count for then??? Is it a leaf's index in the node's array?
  // -  parallel indices array? Nodes. Indices.

  int nodeIndex = static_cast<int>(nodes.size());
  nodes.push_back(Node());
  nodes[nodeIndex].start = start;
  nodes[nodeIndex].count = count;

  return nodeIndex;
}

bool BVH::intersect(const std::vector<RayTriangle> &tris, const Ray &ray,
                    float tMin, float tMax, Hit &out) const {
  // TODO(bvh): traverse for the NEAREST hit
  // Walk the tree from the root and leave `out` describing the CLOSEST
  // triangle hit in [tMin, tMax]; return whether there was one.
  //
  // An explicit stack of node indices rather than recursion: this runs once
  // per pixel per bounce, and the call overhead shows up in the frame time.
  //
  // Test a node's box before opening it, and test it against the nearest
  // hit SO FAR, not against tMax -- that shrinking interval is most of what
  // the tree buys you. count > 0 means a leaf: intersect its triangles.
  // Otherwise push the children.
  //
  // On a hit that beats the current nearest, call fillTriangleHit(); it is
  // given, and handles the normal and texture-coordinate interpolation.
  //
  // Precompute invDir = 1/direction once per ray -- AABB::intersect expects
  // it, and recomputing per node puts three divisions in the hot loop.
  (void)tris;
  (void)ray;
  (void)tMin;
  (void)tMax;
  (void)out;
  return false;
}

bool BVH::occluded(const std::vector<RayTriangle> &tris, const Ray &ray,
                   float tMin, float tMax, const Shape *ignore) const {
  // TODO(bvh): traverse for ANY hit -- shadow rays
  // Same walk as intersect(), one stopping rule different: a shadow ray only
  // asks "is anything in the way", so return true at the FIRST hit and stop
  // walking. Nothing shrinks here -- there is no nearest hit to track.
  //
  // `ignore` is the shape the ray started from; skip its triangles. Without
  // that, a surface shadows itself and everything goes black.
  (void)tris;
  (void)ray;
  (void)tMin;
  (void)tMax;
  (void)ignore;
  return false; // nothing occludes anything: the scene renders with no
                // shadows at all, which is a useful first checkpoint
}

float BVH::transmittance(const std::vector<RayTriangle> &tris, const Ray &ray,
                         float tMin, float tMax, const Shape *ignore) const {
  // TODO(bvh): traverse accumulating through transparent surfaces
  // The third stopping rule. occluded() cannot answer this question: it
  // stops at the first triangle, which makes a sheet of glass shadow exactly
  // like a brick.
  //
  // Walk the whole ray, and for every triangle actually hit multiply a
  // running factor by that shape's getTransparency(). Return 1 for a clear
  // line of sight, 0 once anything opaque is in the way.
  //
  // Each surface crossed takes its cut, so a solid block contributes twice
  // -- once entering, once leaving. That is wanted, not a bug: a thick
  // object should shadow more than a pane of glass.
  //
  // Two early exits keep this affordable: an opaque hit ends it outright,
  // and so does a factor small enough to be indistinguishable from black.
  //
  // Returning 1.0f is the no-shadow checkpoint; returning
  // occluded(...) ? 0.0f : 1.0f gives you hard shadows to build on.
  (void)tris;
  (void)ray;
  (void)tMin;
  (void)tMax;
  (void)ignore;
  return 1.0f;
}
