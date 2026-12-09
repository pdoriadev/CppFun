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
#include <cstdlib>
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

  // ???? - are these tMin, tMax params necessary? 
  // Do they provide a bounds?
  // Are they hint variables?

  float currentMin = INFINITY;
  float currentMax = -INFINITY;

  for (int i = 0; i < 3; ++i) {
    float const testMin = (mn[i] - r.origin[i]) * invDir[i];
    float const testMax = (mx[i] - r.origin[i]) * invDir[i];

    // max of possible mins
    currentMin = glm::max(glm::min(testMin, currentMin), glm::min(testMax, currentMin));
    // min of possible maxs
    currentMax = glm::min(glm::max(testMin, currentMax), glm::max(testMax, currentMax));

    if (tMin > tMax) {
      return false;
    }
  }

  // false - intersection is not in [tMin, tMax]
  bool const aboveMin = currentMin > tMin;
  bool const belowMax = currentMax < tMax;
  // false - interval has flipped.
  bool const minBelowMax = currentMin < currentMax;
  // false - box is flat.
  bool const nonFlatBox = minBelowMax && currentMin + 5*1e-6 < currentMax;

  return aboveMin && belowMax && minBelowMax && nonFlatBox;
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
  // 2. Compute determinant ratios u and v.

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
  // 3. Check for valid t. t = 1 - u - v. Check t is within [tMin, tMax]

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


  //////////////////////////////////////////////////////////////////////////
  // brute force implementation. One leaf. No recursion.
  //////////////////////////////////////////////////////////////////////////

  //////////////////////////////////////////////////////////////////////////
  // 0. push a new node to the nodes vector and cache the new node's index.

  nodes.push_back(Node());
  int nodeIndex = nodes.size();

  //////////////////////////////////////////////////////////////////////////
  // 1. constrct AABB box for node.

  // get tri. go through each component of each position vector in tri.
  nodes.at(nodeIndex).box.mn = glm::vec3(INFINITY, INFINITY, INFINITY);
  nodes.at(nodeIndex).box.mx = glm::vec3(-INFINITY, -INFINITY, -INFINITY);
  for (int i = 0; i < tris.size(); ++i) {   // tri index
    for (int v = 0; v < 3; ++v) {           // component index
      glm::vec3 selectedVec;
      switch (v) {
        case 0 : selectedVec = tris.at(i).v0;
        case 1 : selectedVec = tris.at(i).v1;
        case 2 : selectedVec = tris.at(i).v2;
        default : return 0; // INVALID INDEX.
      }

      // find min and max x, y, and z
      for (int c = 0; c < 3; ++c) {
        nodes.at(nodeIndex).box.mn[c] = glm::min(nodes.at(nodeIndex).box.mn[c], selectedVec[c]);
        nodes.at(nodeIndex).box.mx[c] = glm::max(nodes.at(nodeIndex).box.mx[c], selectedVec[c]);
      }
    }
  }

  // check AABB box is valid
  for (int c = 0; c < 3; ++c) {
    if (nodes.at(nodeIndex).box.mn[c] > nodes.at(nodeIndex).box.mx[c]) {
      return false; // INVALID AABB
    }
  }

  //////////////////////////////////////////////////////////////////////////
  // 2. Add all tris to this leaf node.

  nodes.at(nodeIndex).start = 0;
  nodes.at(nodeIndex).count = indices.size();
  for (int i = 0; i < tris.size(); ++i) {
    indices.push_back(i);
  }

  return nodeIndex;
}

//////////////////////////////////////////////////////////////////////////
// Recursive implementation.
//////////////////////////////////////////////////////////////////////////
// tris param - same each call.
// start param - start of indices range for this volume.
// count param - the number of tris in the calling internal node's AABB.
// depth param - number of recursive calls down. increment by 1 each call down. 
int BVH::buildRecursive_non_brute_force (const std::vector<RayTriangle> &tris, int start,
                        int count, int depth) {
  ////////////////////////////////////////////////////////////////////////
  // 1. Build node.
  int nodeIndex = static_cast<int>(nodes.size());
  nodes.push_back(Node());
  nodes.at(nodeIndex).start = start;
  for (int i = start; i < start+count; ++i) {
    RayTriangle tri = tris.at(indices.at(i));
    nodes.at(nodeIndex).box.expand(tri.v0);
    nodes.at(nodeIndex).box.expand(tri.v1);
    nodes.at(nodeIndex).box.expand(tri.v2);
  }

  ////////////////////////////////////////////////////////////////////////
  // EXIT - Leaf node
  if (count <= 4 || depth > 100) {
    nodes.at(nodeIndex).count = count;

    return nodeIndex;
  }

  /////////////////////////////////////////////////////////////////////////
  // Internal node
  /////////////////////////////////////////////////////////////////////////

  /////////////////////////////////////////////////////////////////////////
  // 2. Partition

  int const axis = nodes.at(nodeIndex).box.largestAxis();

  auto partitionByLargestAxis  = [&tris, axis](int const a, int const b) {
    float const ca = (tris[a].v0[axis] + tris[a].v1[axis] + tris[a].v2[axis]) / 3.0f;
    float const cb = (tris[b].v0[axis] + tris[b].v1[axis] + tris[b].v2[axis]) / 3.0f;
    return ca < cb;
  };

  // Sort tri indices based on box's largest axis. Use lambda.
  int const mid = (int)((start+count) * 0.5); // avoids division.
  // https://en.cppreference.com/cpp/algorithm/nth_element
  std::nth_element(indices.begin() + start, 
                   indices.begin() + mid,
                   indices.begin() + start+count,
                   partitionByLargestAxis);
 
  /////////////////////////////////////////////////////////////////////////
  // 3. Recursive calls. Each call creates a node. Cache that node's returned index.
  
  nodes.at(nodeIndex).left = buildRecursive_non_brute_force(tris, start, mid , depth+1);
  nodes.at(nodeIndex).right = buildRecursive_non_brute_force(tris, mid+1, start + count - (mid+1), depth+1);

  return nodeIndex;
}

bool BVH::intersect(const std::vector<RayTriangle> &tris, const Ray &ray,
                    float tMin, float tMax, Hit &out) const {
  // TODO(bvh): traverse for the NEAREST it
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
 
  // sanity check
  if (tMin > tMax) {
   return false;
  }

  if (nodes.size() == 0) {
    return false;
  }

  int nodeIndex = 0;
  std::vector<Node> treeStack;
  treeStack.push_back(nodes.at(nodeIndex));
  
  glm::vec3 const inverseRayDir = 1.0f / ray.direction;
  Node node;
  // update tMin and tMax based on root volume's bounds
  for (int i = 0; i < 3; ++i) {
    float testMin = (node.box.mn[i] - ray.origin[i]) * inverseRayDir[i];
    float testMax = (node.box.mn[i] - ray.origin[i]) * inverseRayDir[i];
    tMin = glm::max(glm::min(testMin, tMin), glm::min(testMax, tMin));
    tMax = glm::min(glm::max(testMin, tMax), glm::max(testMax, tMax));
  }

  while (true) {
    if (treeStack.size() == 0) {
      // No triangle hits after traversal.
      out.hit = false;
      return false;
    }

    node = treeStack.at(treeStack.size() - 1);
    treeStack.pop_back();

    if (node.count > 0) {
      // leaf
      for (int i = node.start; i < node.start + node.count; ++i) {
        float tOut(-1.0f), uOut(-1.0f), vOut(-1.0f);
        out.hit = intersectTriangle(tris.at(i), 
                                    ray,
                                    tMin,
                                    tMax,
                                    tOut, uOut, vOut);

        if (out.hit == false) continue;

        RayTriangle tri = tris.at(i);
        out.t = tOut;
  /*
        out.point = // CALCULATE X, Y, Z FROM BARYCENTRIC
        out.normal = // WORLD SPACE FLIPPED NORMAL
        out.geoNormal = // INTERPOLATED NORMAL BASED ON RAY POINT
  */
        out.shape = tri.shape;
        out.triangle = i;
        out.hasTexCoords = tri.hasTexCoords;
        if (out.hasTexCoords) {
          //out.uv = // interpolated texture coordinate at the hit.
        }
      }
    }

    // internal node

    bool boxHit = node.box.intersect(ray,
                                         inverseRayDir,
                                         tMin,
                                         tMax);

    if (boxHit == false) continue;

    // Traverses left nodes first.
    if (node.right > 0) { 
      treeStack.push_back(nodes.at(node.right));
    }

    if (node.left > 0) { 
      treeStack.push_back(nodes.at(node.left));
    }
  }
  /*
   * Traverse the tree by starting at the root at index 0, then doing
   * a box intersect.
   *    If no box intersect,
   *      If root, return no hit. 
   *      If left-node, go to right sibling.
   *      If right-node, THEN ERROR.
   *    If intersect
   *      If internal node, traverse to the left.
   *      If leaf node, try intersectTriangle for each tri in leaf.
   *        If hits, cache tri. Go through all tris to confirm nearest.
   *          Return hit after going through all tris.
   *        If no hits, 
   *          If left leaf, go to right leaf sibling if it exists.
   *          If right leaf, return no hit. 
   *
   * Tree traversal
   *  - currentNodeIndex = 0;
   *  - nodes.at(currentNodeIndex).left, .right, or .start to go left, right, or up.
   *
   *
   * What I dont' know
   *  - Are tMin and tMax pre-assigned? Are they updated? What are they for? I guess I'm 
   *      passing them into the intersect functions, and those functions need to account for those.
   *      They override the param values right now. 
   *
   *  - test against nearest hit so far. Where am I getting this? It's not tMin.
   *      AABB::intersect() returns true or false - not any hit data. 
   *      Maybe it's based on the centroid of the given box????
   *        I would need to compute the hit? right? that makes sense for a split, but that's not
   *        what we're doing here, right? Maybe this is just for the triangles? I can
   *        get the tri's data because I have the tris vector and indices vector. 
   *        intersectTriangle() returns the barycentric hit data. That includes t. I can
   *        definitely use that instead of tMax. I think that has to be it. 
   *
   *        For
   *
   *      I'm not sure how to test the tMin/max here. Seems like I'd have to reproduce
   *      functionality in triangleIntersect() and AABB::intersect(). 
  */


  out.hit;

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
