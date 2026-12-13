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
#include <iostream>
#include <cstdlib>
#include <glm/exponential.hpp>
#include <glm/matrix.hpp>
#include <limits>

bool const DEBUG = false;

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

  float currentMin = -INFINITY;
  float currentMax = INFINITY;

  for (int i = 0; i < 3; ++i) {
    float testMin = (mn[i] - r.origin[i]) * invDir[i];
    float testMax = (mx[i] - r.origin[i]) * invDir[i];

    // max of possible mins
    currentMin = glm::max(glm::min(testMin, currentMin), glm::min(testMax, currentMin));
    // min of possible maxs
    currentMax = glm::min(glm::max(testMin, currentMax), glm::max(testMax, currentMax));
  }

  bool const minBelowMax = currentMin < currentMax;
  // false - box is flat.
  bool const nonFlatBox = currentMin + 5*1e-6 < currentMax;

/*  if (aboveMin && belowMax && minBelowMax && nonFlatBox) {
    std::cout << "AABB HIT" << std::endl;
  }
 */
  return minBelowMax && nonFlatBox;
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
// https://docs.pyvista.org/examples/99-advanced/ray_trace_moeller.html
// https://en.wikipedia.org/wiki/M%C3%B6ller%E2%80%93Trumbore_intersection_algorithm
// NOT Moller-Trumbore but still helpful
//  https://alelievr.github.io/Modern-Rendering-Introduction/TriangleIntersection/
//
// 3Blue1Brown's explanation for a determinant: https://www.3blue1brown.com/lessons/determinant/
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
  glm::vec3 const cross_dir_edge2 = glm::cross(ray.direction, edge2);
  float const det = glm::dot(edge1, cross_dir_edge2);

  // parallel ray check. ray is parallel to triangle plane. Possible infinite solutions. 
  float const epsilon = 1e-6;
  if (det < epsilon && det > -epsilon) {
    //std::cout << "det is too close to zero: " << det << std::endl;
    return false; 
  }

  ///////////////////////////////////////////////////////////////////////////
  // 2. Compute determinant ratios u and v.
 
  glm::vec3 const v0rayOrigin = ray.origin - tri.v0;
  glm::vec3 const cross_v0rayOrigin_edge1 = glm::cross(v0rayOrigin, edge1);
  
  float uBary = glm::dot(v0rayOrigin, cross_dir_edge2);
  if (uBary < 0 || uBary > det) {
    //std::cout << "u is invalid: " << uBary << std::endl;
    float const mag = glm::sqrt((glm::dot(ray.direction, ray.direction)));
    //std::cout << "determinant: " << det << std::endl;
    return false; // outside triangle.
  }

  float vBary = glm::dot(ray.direction, cross_v0rayOrigin_edge1);
  if (vBary < 0 || uBary + vBary > det) {
    //std::cout << "v is invalid: " << vBary << std::endl;
    return false; // outside triangle.
  }

  ///////////////////////////////////////////////////////////////////////////
  // 3. Check for valid t.

  float const inverseDet = 1.0f / det;
  uBary *= inverseDet;
  vBary *= inverseDet;
  float const t = glm::dot(edge2, cross_v0rayOrigin_edge1) * inverseDet;
  if (t - epsilon < tMin) { /*std::cout << "t is less than tMin. t: " << t << ". tMin: " << tMin << std::endl;*/ return false; }
  if (t - epsilon > tMax) { /*std::cout << "t is greater than tMax. t: " << t << ". tMax: " << tMax << std::endl;*/ return false; }

  ///////////////////////////////////////////////////////////////////////////
  // 4. Ray has hit triangle. Return hit data.

  tOut = t - 2*epsilon; // epsilon offset
  uOut = uBary;
  vOut = vBary;

  //std::cout << "Triangle hit ===========================" << std::endl;

  return true;
}

// ----------------------------------------------------------------- BVH ----

int BVH::buildRecursive_brute_force(const std::vector<RayTriangle> &tris, int start,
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
  // BRUTE-FORCE IMPLEMENTATION. One leaf. No recursion.
  //////////////////////////////////////////////////////////////////////////

  //////////////////////////////////////////////////////////////////////////
  // 0. push a new node to the nodes vector and cache the new node's index.

  std::cout << "Entered BRUTE-FORCE build. No recursive." << std::endl;

  int nodeIndex = nodes.size();
  nodes.push_back(Node());

  //////////////////////////////////////////////////////////////////////////
  // 1. constrct AABB box for node.

  // go through each component of each position vector in tri.
  nodes.at(nodeIndex).box.mn = glm::vec3(INFINITY, INFINITY, INFINITY);
  nodes.at(nodeIndex).box.mx = glm::vec3(-INFINITY, -INFINITY, -INFINITY);
  for (int i = 0; i < tris.size(); ++i) {   // tri index
    for (int v = 0; v < 3; ++v) {           // component index
      glm::vec3 selectedVec;
      switch (v) {
        case 0 : selectedVec = tris.at(i).v0; break;
        case 1 : selectedVec = tris.at(i).v1; break;
        case 2 : selectedVec = tris.at(i).v2; break;
        std::cout << "Invalid vector index" << std::endl;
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
    if (nodes.at(nodeIndex).box.mn[c] + 3*1e-6 > nodes.at(nodeIndex).box.mx[c]) {
      AABB box = nodes.at(nodeIndex).box;
      std::cout << "Invalid AABB.\n"
              << "\tBox Min: " << box.mn[0] << ", " << box.mn[1] << ", " << box.mn[2] << "\n"
              << "\tBox Max: " << box.mx[0] << ", " << box.mx[1] << ", " << box.mx[2]
              << std::endl;
      return false; // INVALID AABB
    }
  }

  //////////////////////////////////////////////////////////////////////////
  // 2. Add all tris to this leaf node.

  for (int i = 0; i < tris.size(); ++i) {
    indices.push_back(i);
  }
  nodes.at(nodeIndex).start = 0;
  nodes.at(nodeIndex).count = indices.size();

  std::cout << "Exiting BRUTE-FORCE build. No recursive." << std::endl;

  return nodeIndex;
}

//////////////////////////////////////////////////////////////////////////
// Recursive implementation.
//////////////////////////////////////////////////////////////////////////
// tris param - same each call.
// start param - start of indices range for this volume.
// count param - the number of tris in the calling internal node's AABB.
// depth param - number of recursive calls down. increment by 1 each call down. 
int BVH::buildRecursive(const std::vector<RayTriangle> &tris, int start,
                        int count, int depth) {
  if (DEBUG) {
    std::cout << "Entered build recursive." << std::endl;
    std::cout << "start: " << start << "    "
              << "count: " << count << "    "
              << "depth: " << depth << "    "
              << "node index: " << "????"
              << std::endl;
  }

  ////////////////////////////////////////////////////////////////////////
  // 1. Build node.
  int nodeIndex = static_cast<int>(nodes.size());
  nodes.push_back(Node());
  nodes.at(nodeIndex).start = start;
  //std::cout <<"pre-expand box." << std::endl;
  for (int i = start; i < start+count; ++i) {
    RayTriangle tri = tris.at(indices.at(i));
    nodes.at(nodeIndex).box.expand(tri.v0);
    nodes.at(nodeIndex).box.expand(tri.v1);
    nodes.at(nodeIndex).box.expand(tri.v2);
  }
  //std::cout <<"expanded box." << std::endl;
  ////////////////////////////////////////////////////////////////////////
  // EXIT - Leaf node
  if (count <= 4 || depth > 100) {
    nodes.at(nodeIndex).count = count;

    if (DEBUG) {
      std::cout << "Exiting build recursive. LEAF." << std::endl;
      std::cout << "start: " << start << "    " 
                << "count: " << count << "    "
                << "depth: " << depth
                << "node index: " << nodeIndex 
                << std::endl;
      std::string nodesVectorStr = " [ ";
      for(int i = start; i < start + count; ++i) {
        nodesVectorStr += std::to_string(indices.at(i));
        if (i+1 < start+count) nodesVectorStr += ", ";
      }
      nodesVectorStr += " ]";
      std::cout << nodesVectorStr
                << "\n=============================================="
                << std::endl;
    }

    return nodeIndex;
  }

  /////////////////////////////////////////////////////////////////////////
  // Internal node
  /////////////////////////////////////////////////////////////////////////

  /////////////////////////////////////////////////////////////////////////
  // 2. Partition

  int const axis = nodes.at(nodeIndex).box.largestAxis();

  // lambda function reference
  // https://www.learncpp.com/cpp-tutorial/introduction-to-lambdas-anonymous-functions/
  auto partitionByLargestAxis  = [&tris, axis](int const a, int const b) {
    float const ca = (tris[a].v0[axis] + tris[a].v1[axis] + tris[a].v2[axis]) / 3.0f;
    float const cb = (tris[b].v0[axis] + tris[b].v1[axis] + tris[b].v2[axis]) / 3.0f;
    return ca < cb;
  };

  // Sort tri indices based on box's largest axis. Use lambda.
  int const mid = start + (int)(count * 0.5); // avoids division.
  // https://en.cppreference.com/cpp/algorithm/nth_element
  std::nth_element(indices.begin() + start, 
                   indices.begin() + mid,
                   indices.begin() + start+count, // exclusive?
                   partitionByLargestAxis);
 
  /////////////////////////////////////////////////////////////////////////
  // 3. Recursive calls. Each call creates a node. Cache that node's returned index.
 
  // TODO ????? - count is originally passed in from BVH.cpp. It equals tris.size(). That's one number greater than the last index. 
  //    BREAKS THIS? OUT OF BOUNDS??
  //    start is inclusive.
  //    count is exclusive.
  //    Index Bounds = [start, start+count-1] or [start, start+count)
  nodes.at(nodeIndex).left = buildRecursive(tris, start, mid - start, depth+1);
  nodes.at(nodeIndex).right = buildRecursive(tris, mid, start + count - mid, depth+1);

  if (DEBUG) {
    std::cout << "Exiting build recursive. INTERNAL." << std::endl;
    std::cout << "start: " << start << "    "
              << "count: " << count << "    "
              << "depth: " << depth << "    "
              << "node index: " << nodeIndex 
              << std::endl;
    std::string nodesVectorStr = " [ ";
    for(int i = start; i < start + count; ++i) {
      nodesVectorStr += std::to_string(indices.at(i));
      if (i+1 < start+count) nodesVectorStr += ", ";
    }
    nodesVectorStr += " ]";
    std::cout << nodesVectorStr
              << "\n=============================================="
              << std::endl;
  }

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

  // std::cout << "Entered BVH::intersect" << std::endl;

  // sanity check
  if (tMin + 3*1e-6 > tMax) { return false; }
  if (nodes.size() == 0) { return false; }

  // std::cout << "Passed sanity checks" << std::endl;

  Node node = nodes.at(0);
  // avoids divisions in the intersect hot loops.
  glm::vec3 const inverseRayDir = 1.0f / ray.direction;

  // update tMin and tMax based on root volume's bounds
  for (int i = 0; i < 3; ++i) {
    float testMin = (node.box.mn[i] - ray.origin[i]) * inverseRayDir[i];
    float testMax = (node.box.mn[i] - ray.origin[i]) * inverseRayDir[i];
    tMin = glm::max(glm::min(testMin, tMin), glm::min(testMax, tMin));
    tMax = glm::min(glm::max(testMin, tMax), glm::max(testMax, tMax));
  }

  if (tMin + 3*1e-6 > tMax) {
    std::cout << "ERROR - BVH::intersect(). Bad BVH? Or bad tMin/tMax calculation?" << std::endl;
    return false;
  }

  int nearestTriIndex = -1;
  float tOutCached(-1.0f), uOutCached(-1.0f), vOutCached(-1.0f);
  std::vector<Node> treeStack;
  treeStack.reserve(nodes.size());
  treeStack.push_back(node);
  for(int i = 0; i < nodes.size(); ++i) {
    treeStack.push_back(nodes.at(i));
  }
  // std::cout << "Pre-loop checks passed." << std::endl;
  while (treeStack.size() > 0) {
    node = treeStack.at(treeStack.size() - 1);
    treeStack.pop_back();
    if (node.count == 0) continue;
 
    //////////////////////////////////////////////////////////////////////
    // Leaf and Internal Node - Box-intersect check
    float const currentTMax = tOutCached < 0 ? tMax : tOutCached;

    bool boxHit = node.box.intersect(ray, inverseRayDir, tMin, currentTMax);
    if (boxHit == false) continue;

    //////////////////////////////////////////////////////////////////////
    // internal node
    if (node.count == 0) {
      if (node.right > 0) { 
        treeStack.push_back(nodes.at(node.right));
      }

      if (node.left > 0) { 
        treeStack.push_back(nodes.at(node.left));
      }

      continue;
    }

    /////////////////////////////////////////////////////////////
    // leaf node
    int const endIndex = node.start + node.count - 1;
    // index bounds sanity checks
    if (endIndex > indices.size() - 1) { 
      std::cout << "endIndex is greater than indices.size() - 1: \n"
                << "\tendIndex = " << endIndex << "\n"
                << "\tindices.size() - 1 = " << indices.size() - 1 
                << std::endl;
      std::cout << "Exiting with false" << std::endl;
      return false;
    }
    if (indices.at(endIndex) > tris.size() - 1) { 
      std::cout << "indices.at(endIndex) is greater than tris.size() - 1: \n"
                << "\tindices.at(endIndex) = " << endIndex << "\n"
                << "\ttris.size() - 1 = " << tris.size() - 1 
                << std::endl;
      std::cout << "Exiting with false" << std::endl;
      return false;
    }

    // endIndex is not being used correclty. It is the index for the triangle index stored in indices. 
    for (int i = node.start; i <= endIndex; ++i) {
      float tOut(-1.0f), uOut(-1.0f), vOut(-1.0f);

      out.hit = intersectTriangle(tris.at(indices.at(i)), ray, tMin, currentTMax,
                                  tOut, uOut, vOut);

      if (out.hit == false) continue;

      // first hit
      if (tOutCached < 0) {
        tOutCached = tOut;
        uOutCached = uOut;
        vOutCached = vOut;
        nearestTriIndex = i;

        continue;
      }

      // hit is further than closest. epsilon is included in tOut.
      if (tOut > tOutCached) continue;

      // new closest hit
      tOutCached = tOut;
      uOutCached = uOut;
      vOutCached = vOut;
      nearestTriIndex = i;
    }

    continue;
  }

  if (nearestTriIndex < 0) {
    //std::cout << "Completed intersection loop. NO HIT.\n"
    //          << "Exiting BVH::intersect(). return false.\n" << std::endl;
    return false; 
  }

  // std::cout << "Completed intersection loop with hit. About to call fillTriangleHit().\n" << std::endl;

  out.hit = true;
  fillTriangleHit(tris.at(indices.at(nearestTriIndex)),
                  nearestTriIndex,
                  ray,
                  tOutCached, uOutCached, vOutCached,
                  out);

  // std::cout << "Exiting BVH::intersect(). return true." << std::endl;
  return true;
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

  if (nodes.size() == 0) return false;
  if (tMin > tMax) return false;

  std::vector<Node> treeStack = {nodes.at(0)};
  treeStack.reserve(nodes.size() / 2);

  glm::vec3 const invRay = 1.0f / ray.direction;
  float current_t_max = tMax;

  Node node;
  while(treeStack.size() > 0) {
    node = treeStack.at(treeStack.size() - 1);
    treeStack.pop_back();

    ////////////////////////////////////////////////////////////////
    // INTERNAL AND LEAF NODE - BOX INTERSECT
    bool boxHit = node.box.intersect(ray, invRay, tMin, current_t_max);
    if (boxHit == false) return false;

    for (int c = 0; c < 3; ++c) {
      float const minTest = node.box.mn[c] - ray.origin[c] * invRay[c];
      float const maxTest = node.box.mn[c] - ray.origin[c] * invRay[c];
      current_t_max = glm::min(glm::max(current_t_max, minTest), 
                               glm::max(current_t_max, maxTest));
    }

    ///////////////////////////////////////////////////////////////
    // INTERNAL NODE - PUSH CHILD NODES
    if (node.count == 0) {
      if (node.left > 0) { treeStack.push_back(nodes.at(node.left));}
      if (node.right > 0) { treeStack.push_back(nodes.at(node.right));}
      continue;
    }

    ////////////////////////////////////////////////////////////////
    // LEAF NODE - TRI INTERSECT
    int const endIndex = node.start + node.count - 1;
    for (int i = node.start; i <= endIndex; ++i) {
      RayTriangle tri = tris.at(indices.at(i));
      if (tri.shape == ignore) continue;

      float uOut, vOut, tOut;
      bool triHit = intersectTriangle(tri, ray, tMin, current_t_max, 
                                      tOut, uOut, vOut);
      if (triHit) {
        if (DEBUG) {
          std::cout << "occluded() ray hit" << std::endl;
        }
        return true; // has shadow
      }
    }
  }

  return false; // no shadows
}


//////////////////////////////////////////////////////////////////////////////
// tMax - explicitly set to only go as far as the distance between surface and light.
//      - Not overriden like in other methods. We want every surface the light passes through.
float BVH::transmittance(const std::vector<RayTriangle> &tris, const Ray &ray,
                         float tMin, float const tMax, const Shape *ignore) const {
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


  ///////////////////////////////////////////////////////////////////////////
  // STACK ALLOCATION OPTIMIZATION
  // No re-allocations after reserve.
  std::vector<int> treeStack = {0}; // int stack. smaller than Node. Packed.
  {
    int depth = 0;
    for(int nodeIndex = 0; ; ) {
      if (nodes.at(nodeIndex).left < 0) break; // balanced tree. Don't check right.
      ++depth;
      nodeIndex = nodes.at(nodeIndex).left;
    }
    treeStack.reserve(depth+1); // adding 1 for sanity edge-case.
  }

  ///////////////////////////////////////////////////////////////////////////
  // INTERSECT LOOP
  float reach = 1.0f;
  glm::vec3 const invRayDir = 1.0f / ray.direction;

  while(treeStack.size() > 0) {
    Node const node = nodes.at(treeStack.at((treeStack.size() - 1)));
    treeStack.pop_back();
 
    ///////////////////////////////////////////////////////////////////////////
    // INTERNAL AND LEAF NODES. Box-intersect
    bool const boxHit = node.box.intersect(ray, invRayDir, tMin, tMax);
    if (boxHit == false) continue;

    ///////////////////////////////////////////////////////////////////////////
    // INTERNAL NODES. Push children on the stack.
    if (node.count == 0) {
      if (node.left > 0) treeStack.push_back(node.left);
      if (node.right > 0) treeStack.push_back(node.right);
      continue;
    }

    ///////////////////////////////////////////////////////////////////////////
    // LEAF NODES. Check for tri intersects
    for (int i = node.start; i < node.start + node.count; ++i) {
      RayTriangle const tri = tris.at(indices.at(i));
      if (tri.shape == ignore) continue;

      float fakeOut(-1.0f); // not using out variables. faked.
      bool triIntersect = intersectTriangle(tri, ray, tMin, tMax, 
                                            fakeOut, fakeOut, fakeOut);
      if (triIntersect == false) continue;

      float const transparency = tri.shape->getMaterial().transparency; // 0 = opaque. 1.0 = transparent.
      reach *= transparency; // no change for fully transparent materials
      if (reach < 0.01f) return 0.0f;
    }
  }

  return reach;
}
