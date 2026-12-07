// ===========================================================================
// IllusionLab 3D  -  interactive 3D optical illusion explorer (single-file main.cpp)
//
// Needs: GLFW, GLM, glad (GL 3.3 core, "glad/gl.h"), Dear ImGui (+ GLFW/OpenGL3 backends).
// Optional: put miniaudio.h next to this file for chime / whoosh / click / ambient sounds.
// It no longer needs Camera.h - a first-person camera with yaw/pitch is built in below.
//
// Sections:  1 State  2 Geometry  3 Camera+collision  4 Illusion engine (ray sliding)
//            5 Overlay (DDA lines, vanishing points)  6 Audio  7 Application
// ===========================================================================
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"



// ===========================================================================
// 1. STATE
// ===========================================================================

// State.h - every user-tunable parameter lives here so the UI, the illusion
// engine and the renderer all read from one place.

enum SceneId { SCENE_AMES = 0, SCENE_PENROSE, SCENE_PONZO, SCENE_WINDOW, SCENE_NECKER, SCENE_TRANSFORM, SCENE_COUNT };

struct AppState {
    int   scene = SCENE_AMES;
    bool  animate = true;
    float animSpeed = 1.0f;

    // ---- Reveal ----
    float revealT = 0.0f;       // geometry morph: 0 = apparent shape, 1 = true geometry (eye fixed)
    float camReveal = 0.0f;     // camera reveal: 0 = current camera, 1 = reveal viewpoint
    bool  autoReveal = false;

    // ---- User object rotation ----
    float objYaw = 0.f, objPitch = 0.f;
    bool  autoRotate = false;
    float autoRotSpeed = 30.f;

    // ---- Projection ----
    int   projType = 0;         // 0 perspective, 1 orthographic, 2 oblique
    float fov = 55.f;
    float obliqueShear = 0.45f, obliqueAngle = 40.f;

    // ---- Camera / sweet spot ----
    bool  flyMode = false;
    float walkSpeed = 2.5f;
    float tolPos = 0.10f;       // metres (spec example: 0.05, widened a little for hand control)
    float tolAng = 4.0f;        // degrees
    bool  peephole = false;

    // ---- Lighting ----
    bool  lighting = true, smoothShading = true, shadows = true, wireframe = false, showLightBulb = true;
    glm::vec3 lightPos{ 0.f, 6.f, 5.f };
    float lightIntensity = 1.0f, ambient = 0.25f, specular = 0.35f, shininess = 32.f, shadowAlpha = 0.45f;
    bool  dirLight = true;
    glm::vec3 dirLightDir{ -0.4f, -1.0f, -0.3f };
    float dirIntensity = 0.35f;

    // ---- Illusion parameters ----
    float amesKLeft = 1.35f, amesKRight = 0.72f;   // ray-sliding factors for left / right back corners
    bool  showCeiling = true;
    float ponzoConv = 0.5f;
    float windowSpeed = 40.f, trapRatio = 1.5f;

    // ---- Overlays / tools ----
    bool showVP = false, measureMode = false;
    bool quizMode = false;

    // ---- Stereo ----
    bool  stereo = false;
    float eyeSep = 0.065f;

    // ---- 3D transform showcase (scene 5, from the original code) ----
    float tfOffX = 0, tfOffY = 0, tfOffZ = 0, tfScale = 1.35f, tfRot = 0, tfAmp = 1.25f;
    bool  tfTranslate = true, tfRotateAxes = true, tfPulse = true;

    // ---- Extras carried over from the original project ----
    bool  illusionOn = true;                  // I key: off = k=1 everywhere (people look equal / flat triangle)
    int   colorTheme = 0, lightLevel = 1, shadingMode = 0, animPreset = 1, demoPreset = 0;
    bool  fogEnabled = false; float fogDensity = 0.035f;
    bool  materialEditor = false; float materialColor[3] = { 0.82f, 0.72f, 0.58f };
    bool  lightAnim = false; float lightAnimRadius = 3.f, lightAnimSpeed = 0.8f;
    float manualRot[3] = { 0.f, 0.f, 0.f };
    float figureA = 0.85f, figureB = 0.85f;   // TRUE sizes of the left / right person (equal by default)
    bool  floorPattern = true, surfaceTexture = true, propCollision = true;

    // ---- Audio ----
    bool  sound = true, ambientSound = true;
    float volume = 0.6f;
};

// ===========================================================================
// 2. GEOMETRY (models, normals, shadow matrix, picking)
// ===========================================================================

// Geometry.h - CPU-side scene builder.
// Everything is generated in WORLD space each frame (the scene is small), with
// real face normals (flat) and optional smooth normals, so the shader never has
// to guess normals from screen-space derivatives.

struct Vertex { glm::vec3 p, nf, ns, c; };           // position, flat normal, smooth normal, colour
struct Edge { glm::vec3 a, b; int cls; };            // edge used by the vanishing-point overlay
struct MeasurePair { glm::vec3 a, b; std::string label; };
struct AABB { glm::vec3 mn, mx; bool wall = false; };

struct Scene {
    std::vector<Vertex> v;
    std::vector<std::pair<int, int>> casters;        // [first,last) vertex ranges that cast planar shadows
    std::vector<Edge> edgesReal, edgesApp;           // true edges / apparent (pre-slide) edges
    std::vector<AABB> colliders;
    std::vector<MeasurePair> measures;
    glm::vec4 shadowPlane{ 0.f, 1.f, 0.f, 0.f };     // a*x + b*y + c*z + d = 0

    void clear() {
        v.clear(); casters.clear(); edgesReal.clear(); edgesApp.clear();
        colliders.clear(); measures.clear(); shadowPlane = glm::vec4(0, 1, 0, 0);
    }
    void markCaster(size_t start) {
        if (v.size() <= start) return;
        if (!casters.empty() && casters.back().second == (int)start) casters.back().second = (int)v.size();
        else casters.push_back({ (int)start, (int)v.size() });
    }
};

inline void addTri(Scene& sc, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 col,
                   const glm::vec3* smooth = nullptr, bool cast = false)
{
    size_t s = sc.v.size();
    glm::vec3 n = glm::cross(b - a, c - a);
    float l = glm::length(n);
    n = l > 1e-12f ? n / l : glm::vec3(0, 1, 0);
    sc.v.push_back({ a, n, smooth ? smooth[0] : n, col });
    sc.v.push_back({ b, n, smooth ? smooth[1] : n, col });
    sc.v.push_back({ c, n, smooth ? smooth[2] : n, col });
    if (cast) sc.markCaster(s);
}

inline void addQuad(Scene& sc, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 col, bool cast = false)
{
    addTri(sc, a, b, c, col, nullptr, cast);
    addTri(sc, a, c, d, col, nullptr, cast);
}

inline void addCollider(Scene& sc, glm::vec3 mn, glm::vec3 mx, bool wall = false)
{
    if (mx.y > 0.1f && mn.y < 1.9f) sc.colliders.push_back({ mn, mx, wall });   // only things at body height block walking
}

// Hexahedron from 8 corners: c[0..3] = front face loop, c[4..7] = back face loop (same order).
inline void addHexa(Scene& sc, const glm::vec3* c, glm::vec3 col, bool cast = false, bool solid = false)
{
    addQuad(sc, c[0], c[1], c[2], c[3], col, cast);
    addQuad(sc, c[7], c[6], c[5], c[4], col, cast);
    addQuad(sc, c[0], c[1], c[5], c[4], col, cast);
    addQuad(sc, c[1], c[2], c[6], c[5], col, cast);
    addQuad(sc, c[2], c[3], c[7], c[6], col, cast);
    addQuad(sc, c[3], c[0], c[4], c[7], col, cast);
    if (solid) {
        glm::vec3 mn = c[0], mx = c[0];
        for (int i = 1; i < 8; ++i) { mn = glm::min(mn, c[i]); mx = glm::max(mx, c[i]); }
        addCollider(sc, mn, mx);
    }
}

// Unit cube [-0.5,0.5]^3 transformed by M.
inline void addBoxM(Scene& sc, const glm::mat4& M, glm::vec3 col, bool cast = false, bool solid = false)
{
    static const glm::vec3 L[8] = {
        {-.5f,-.5f, .5f}, { .5f,-.5f, .5f}, { .5f, .5f, .5f}, {-.5f, .5f, .5f},
        {-.5f,-.5f,-.5f}, { .5f,-.5f,-.5f}, { .5f, .5f,-.5f}, {-.5f, .5f,-.5f} };
    glm::vec3 c[8];
    for (int i = 0; i < 8; ++i) c[i] = glm::vec3(M * glm::vec4(L[i], 1.f));
    addHexa(sc, c, col, cast, solid);
}

// Square-section bar between two world points.
inline void addBar(Scene& sc, glm::vec3 p0, glm::vec3 p1, float thick, glm::vec3 col, bool cast = false, bool solid = false)
{
    glm::vec3 d = p1 - p0;
    float len = glm::length(d);
    if (len < 1e-6f) return;
    d /= len;
    glm::vec3 up = std::fabs(d.y) > 0.95f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
    glm::vec3 s = glm::normalize(glm::cross(d, up)) * (thick * 0.5f);
    glm::vec3 u = glm::normalize(glm::cross(s, d)) * (thick * 0.5f);
    glm::vec3 c[8] = { p0 - s - u, p0 + s - u, p0 + s + u, p0 - s + u,
                       p1 - s - u, p1 + s - u, p1 + s + u, p1 - s + u };
    addHexa(sc, c, col, cast, solid);
}

// Ellipsoid with flat + smooth normals (so the smooth/flat toggle visibly matters).
inline void addSphere(Scene& sc, glm::vec3 centre, glm::vec3 radii, glm::vec3 col, bool cast = false,
                      int seg = 12, int stk = 8)
{
    const float PI = 3.14159265f;
    auto pt = [&](float phi, float th) { return glm::vec3(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th)); };
    for (int i = 0; i < stk; ++i)
        for (int j = 0; j < seg; ++j) {
            float p1 = PI * i / stk, p2 = PI * (i + 1) / stk, t1 = 2 * PI * j / seg, t2 = 2 * PI * (j + 1) / seg;
            glm::vec3 d[4] = { pt(p1, t1), pt(p2, t1), pt(p2, t2), pt(p1, t2) };
            glm::vec3 P[4], N[4];
            for (int k = 0; k < 4; ++k) { P[k] = centre + d[k] * radii; N[k] = glm::normalize(d[k] / radii); }
            glm::vec3 s1[3] = { N[0], N[1], N[2] }, s2[3] = { N[0], N[2], N[3] };
            addTri(sc, P[0], P[1], P[2], col, s1, cast);
            addTri(sc, P[0], P[2], P[3], col, s2, cast);
        }
}

inline void addDisc(Scene& sc, glm::vec3 centre, float radius, glm::vec3 col, int seg = 28)
{
    const float PI = 3.14159265f;
    for (int i = 0; i < seg; ++i) {
        float a1 = 2 * PI * i / seg, a2 = 2 * PI * (i + 1) / seg;
        addTri(sc, centre, centre + glm::vec3(std::cos(a1), 0, std::sin(a1)) * radius,
               centre + glm::vec3(std::cos(a2), 0, std::sin(a2)) * radius, col);
    }
}

inline void addFloorGrid(Scene& sc, float x0, float x1, float z0, float z1, float y, float tile,
                         glm::vec3 colA, glm::vec3 colB)
{
    int nx = (int)std::ceil((x1 - x0) / tile), nz = (int)std::ceil((z1 - z0) / tile);
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < nz; ++j) {
            float a = x0 + i * tile, b = a + tile, c = z0 + j * tile, d = c + tile;
            addQuad(sc, { a, y, c }, { b, y, c }, { b, y, d }, { a, y, d }, ((i + j) & 1) ? colA : colB);
        }
}

// Plane (a,b,c,d) through three points, normal oriented to point up.
inline glm::vec4 planeFrom3(glm::vec3 a, glm::vec3 b, glm::vec3 c)
{
    glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
    if (n.y < 0) n = -n;
    return glm::vec4(n, -glm::dot(n, a));
}

// Planar projected shadow matrix:  S = (plane . L) I - L * plane^T   (L homogeneous, w=1 for a point light).
inline glm::mat4 planarShadowMatrix(const glm::vec4& plane, const glm::vec4& L)
{
    float d = glm::dot(plane, L);
    glm::mat4 M(0.0f);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) M[c][r] = (c == r ? d : 0.f) - L[r] * plane[c];
    return M;
}

// Moller-Trumbore ray / triangle test against the whole scene (used by the measure tool).
inline bool pickScene(const Scene& sc, glm::vec3 ro, glm::vec3 rd, float& tBest)
{
    bool hit = false; tBest = 1e30f;
    for (size_t i = 0; i + 2 < sc.v.size(); i += 3) {
        const glm::vec3 &a = sc.v[i].p, &b = sc.v[i + 1].p, &c = sc.v[i + 2].p;
        glm::vec3 e1 = b - a, e2 = c - a, p = glm::cross(rd, e2);
        float det = glm::dot(e1, p);
        if (std::fabs(det) < 1e-9f) continue;
        float inv = 1.f / det;
        glm::vec3 tv = ro - a;
        float u = glm::dot(tv, p) * inv;
        if (u < 0 || u > 1) continue;
        glm::vec3 q = glm::cross(tv, e1);
        float w = glm::dot(rd, q) * inv;
        if (w < 0 || u + w > 1) continue;
        float t = glm::dot(e2, q) * inv;
        if (t > 1e-4f && t < tBest) { tBest = t; hit = true; }
    }
    return hit;
}

// ===========================================================================
// 3. CAMERA + COLLISION
// ===========================================================================

// FPCamera.h - first-person camera (replaces Camera.h) with circle-vs-AABB collision.

struct FPCamera {
    glm::vec3 pos{ 0.f, 1.6f, 7.f };
    float yaw = -90.f, pitch = 0.f;

    glm::vec3 front() const {
        float y = glm::radians(yaw), p = glm::radians(pitch);
        return glm::normalize(glm::vec3(std::cos(y) * std::cos(p), std::sin(p), std::sin(y) * std::cos(p)));
    }
    glm::vec3 right() const { return glm::normalize(glm::cross(front(), glm::vec3(0, 1, 0))); }
    glm::mat4 view() const { return glm::lookAt(pos, pos + front(), glm::vec3(0, 1, 0)); }

    void look(float dx, float dy, float sens = 0.12f) {
        yaw += dx * sens;
        pitch = glm::clamp(pitch + dy * sens, -89.f, 89.f);
    }
    void setDir(glm::vec3 d) {
        d = glm::normalize(d);
        if (std::fabs(d.x) + std::fabs(d.z) > 1e-4f) yaw = glm::degrees(std::atan2(d.z, d.x));
        pitch = glm::clamp(glm::degrees(std::asin(glm::clamp(d.y, -1.f, 1.f))), -89.f, 89.f);
    }
    void lookAtPoint(glm::vec3 target) { setDir(target - pos); }
};

// Push the camera (a vertical cylinder of given radius) out of every AABB in the XZ plane.
inline void resolveCollisions(glm::vec3& p, const std::vector<AABB>& boxes, float radius, bool includeProps = true)
{
    for (int iter = 0; iter < 3; ++iter)
        for (const AABB& b : boxes) {
            if (!b.wall && !includeProps) continue;
            float cx = glm::clamp(p.x, b.mn.x, b.mx.x), cz = glm::clamp(p.z, b.mn.z, b.mx.z);
            float dx = p.x - cx, dz = p.z - cz, d2 = dx * dx + dz * dz;
            if (d2 >= radius * radius) continue;
            if (d2 > 1e-8f) {
                float d = std::sqrt(d2), push = radius - d;
                p.x += dx / d * push; p.z += dz / d * push;
            } else {                              // centre inside the box: leave by the shortest axis
                float l = p.x - b.mn.x, r = b.mx.x - p.x, f = p.z - b.mn.z, k = b.mx.z - p.z;
                float m = std::min(std::min(l, r), std::min(f, k));
                if (m == l) p.x = b.mn.x - radius; else if (m == r) p.x = b.mx.x + radius;
                else if (m == f) p.z = b.mn.z - radius; else p.z = b.mx.z + radius;
            }
        }
}

// ===========================================================================
// 4. ILLUSION ENGINE (ray sliding V = E + k(A - E))
// ===========================================================================

// Illusions.h - the illusion engine.
//
// Core idea (ray sliding): choose the APPARENT shape A seen from the sweet-spot
// eye E, then build the REAL vertex  V = E + k * (A - E).
// Every point on the same ray from E projects to the same screen position, so
// the picture is identical for any k while the real depth differs.
// Reveal (geometry morph): k(t) = 1 + (k - 1) * t, so t=0 is the apparent
// shape and t=1 is the true geometry, with the eye fixed.

struct SceneMeta {
    const char* name;
    glm::vec3 E;          // sweet-spot eye position
    glm::vec3 target;     // point the camera must look at from E
    glm::vec3 revPos, revTarget;   // camera-reveal viewpoint
    glm::vec3 pivot;      // pivot for user rotation
    const char* caption;
};

inline const SceneMeta& sceneMeta(int i)
{
    static const SceneMeta M[SCENE_COUNT] = {
        { "Ames room", {0, 1.6f, 7}, {0, 1.6f, -1}, {0, 12, -1.5f}, {0, 0, -2.5f}, {0, 0, 0},
          "From the sweet spot the room looks rectangular, so the person on the left looks tiny and the one on the right looks huge. "
          "The room is really slanted: the 'small' person is simply much farther away. Use the reveal sliders to expose it." },
        { "Impossible triangle (Penrose)", {0, 1.6f, 5}, {0, 1.9f, -1}, {10, 2.2f, -3.4f}, {0, 1.9f, -3.4f}, {0, 1.9f, -3.4f},
          "Three square bars appear to join into a closed triangle. In reality they sit at different depths and only line up from this one viewpoint. "
          "Rotate the object or use the camera reveal to see the gap." },
        { "Ponzo (railway)", {0, 1.6f, 6}, {0, 0.2f, -6}, {0, 14, -3}, {0, 0, -5}, {0, 0, 0},
          "Two bars of EQUAL true length lie between the rails. The converging rails are a depth cue that changes how long each bar looks. "
          "Measure them, change the convergence, or switch to orthographic projection." },
        { "Rotating trapezoid window", {0, 1.6f, 5}, {0, 1.7f, 0}, {0, 9, 1}, {0, 1.7f, 0}, {0, 1.7f, 0},
          "A trapezoid rotating steadily about its vertical axis can look like it swings back and forth, because the longer edge is read as nearer. "
          "Change the speed and the trapezoid ratio." },
        { "Ambiguous cube (Necker)", {0, 1.6f, 6}, {0, 1.7f, 0}, {6, 2.5f, 3}, {0, 1.7f, 0}, {0, 1.7f, 0},
          "A wireframe cube has no depth cue, so its front face flips. Perspective, lighting and shadows resolve it. "
          "Use the presets to remove or restore those cues." },
        { "3D transform demo", {0, 1.6f, 5}, {0, 1.5f, -4}, {7, 4, 2}, {0, 1.5f, -4}, {0, 0, 0},
          "Translation, rotation about X/Y/Z and scaling applied with model matrices." },
    };
    return M[i];
}

// ---------------------------------------------------------------- colour themes (T key)
struct Theme {
    glm::vec3 floorA, floorB, left1, left2, right1, right2, back1, back2, ceil1, ceil2, person1, person2, envA, envB;
};
inline const Theme& theme(int i)
{
    static const Theme T[3] = {
        { {.78f,.72f,.60f}, {.33f,.29f,.27f}, {.40f,.55f,.72f}, {.33f,.46f,.62f}, {.55f,.66f,.45f}, {.46f,.56f,.38f},
          {.70f,.48f,.38f}, {.62f,.42f,.33f}, {.30f,.31f,.38f}, {.26f,.27f,.34f}, {.20f,.80f,.30f}, {.20f,.40f,.90f},
          {.30f,.30f,.34f}, {.22f,.22f,.26f} },
        { {.70f,.78f,.85f}, {.22f,.30f,.38f}, {.25f,.65f,.75f}, {.20f,.55f,.65f}, {.45f,.70f,.45f}, {.38f,.60f,.38f},
          {.35f,.55f,.75f}, {.30f,.48f,.68f}, {.18f,.22f,.28f}, {.15f,.19f,.25f}, {.95f,.75f,.20f}, {.90f,.35f,.25f},
          {.22f,.28f,.34f}, {.16f,.22f,.28f} },
        { {.85f,.60f,.75f}, {.35f,.20f,.35f}, {.75f,.35f,.55f}, {.65f,.28f,.48f}, {.65f,.45f,.30f}, {.55f,.38f,.25f},
          {.60f,.42f,.68f}, {.52f,.35f,.60f}, {.32f,.18f,.24f}, {.27f,.15f,.20f}, {.30f,.80f,.65f}, {.45f,.55f,.95f},
          {.34f,.24f,.32f}, {.26f,.17f,.25f} } };
    return T[i < 0 ? 0 : (i > 2 ? 2 : i)];
}

// Large environment floor used by every scene except the Ames room.
inline void envFloor(Scene& sc, const AppState& S, float tile)
{
    const Theme& T = theme(S.colorTheme);
    addFloorGrid(sc, -12, 12, -16, 10, 0.f, tile, T.envA, S.floorPattern ? T.envB : T.envA);
}

// ---------------------------------------------------------------- core maths
inline glm::vec3 slideV(const glm::vec3& E, const glm::vec3& A, float k, float t)
{
    float kt = 1.f + (k - 1.f) * t;          // reveal interpolation
    return E + kt * (A - E);                 // ray sliding
}

// k-field of the Ames room. 1/k is affine in x, so every wall / floor / ceiling plane stays PLANAR after sliding.
inline float amesK(const AppState& S, const glm::vec3& A)
{
    if (!S.illusionOn) return 1.f;
    float u = (A.x + 3.f) / 6.f;
    return 1.f / ((1.f - u) / S.amesKLeft + u / S.amesKRight);
}

inline glm::mat4 objRot(const AppState& S, glm::vec3 pivot, float extraYawDeg = 0.f)
{
    glm::mat4 M(1.f);
    M = glm::translate(M, pivot);
    M = glm::rotate(M, glm::radians(S.objYaw + extraYawDeg), glm::vec3(0, 1, 0));
    M = glm::rotate(M, glm::radians(S.objPitch), glm::vec3(1, 0, 0));
    return glm::translate(M, -pivot);
}

// The model matrix shown in the matrix panel.
inline glm::mat4 modelMatrixFor(const AppState& S, float tm)
{
    const SceneMeta& m = sceneMeta(S.scene);
    switch (S.scene) {
    case SCENE_PENROSE: case SCENE_NECKER: return objRot(S, m.pivot, S.autoRotate ? tm * S.autoRotSpeed : 0.f);
    case SCENE_WINDOW: return objRot(S, m.pivot, tm * S.windowSpeed);
    default: return glm::mat4(1.f);
    }
}

// ---------------------------------------------------------------- people
inline void addPerson(Scene& sc, glm::vec3 foot, float scale, glm::vec3 col, float swingDeg)
{
    glm::mat4 I(1.f);
    glm::mat4 base = glm::scale(glm::translate(I, foot), glm::vec3(scale));
    auto part = [&](glm::vec3 pivot, float ang, glm::vec3 off, glm::vec3 size) {
        glm::mat4 M = base * glm::translate(I, pivot) * glm::rotate(I, glm::radians(ang), glm::vec3(1, 0, 0))
                    * glm::translate(I, off) * glm::scale(I, size);
        addBoxM(sc, M, col, true, false);
    };
    part({ 0, 1.02f, 0 }, 0, { 0, 0, 0 }, { .48f, .72f, .26f });                 // torso
    part({ 0, 1.43f, 0 }, 0, { 0, 0, 0 }, { .14f, .18f, .14f });                 // neck
    addSphere(sc, foot + glm::vec3(0, 1.70f, 0) * scale, glm::vec3(.24f, .29f, .23f) * scale, col, true);
    part({ -.34f, 1.40f, 0 }, swingDeg, { 0, -.36f, 0 }, { .14f, .74f, .16f });  // arms
    part({ .34f, 1.40f, 0 }, -swingDeg, { 0, -.36f, 0 }, { .14f, .74f, .16f });
    part({ -.14f, .68f, 0 }, -swingDeg, { 0, -.34f, 0 }, { .16f, .68f, .17f });  // legs
    part({ .14f, .68f, 0 }, swingDeg, { 0, -.34f, 0 }, { .16f, .68f, .17f });
    addSphere(sc, foot + glm::vec3(-.14f, .06f, .05f) * scale, glm::vec3(.11f, .07f, .18f) * scale, col, true, 8, 6);
    addSphere(sc, foot + glm::vec3(.14f, .06f, .05f) * scale, glm::vec3(.11f, .07f, .18f) * scale, col, true, 8, 6);
    addCollider(sc, foot + glm::vec3(-.35f, 0, -.25f) * scale, foot + glm::vec3(.35f, 2.f, .25f) * scale);
}

// ---------------------------------------------------------------- Ames room
inline void buildAmes(Scene& sc, const AppState& S, float tm)
{
    const glm::vec3 E = sceneMeta(SCENE_AMES).E;
    const float t = S.revealT, HW = 3.f, H = 3.2f, ZF = 3.f, ZB = -5.f;
    const Theme& TH = theme(S.colorTheme);
    auto V = [&](float x, float y, float z) { glm::vec3 A(x, y, z); return slideV(E, A, amesK(S, A), t); };

    // floor (checker so the distortion of the tiles is visible)
    for (int i = 0; i < 12; ++i)
        for (int j = 0; j < 16; ++j) {
            float x0 = -HW + i * .5f, x1 = x0 + .5f, z0 = ZF - j * .5f, z1 = z0 - .5f;
            glm::vec3 c = (((i + j) & 1) || !S.floorPattern) ? TH.floorA : TH.floorB;
            addQuad(sc, V(x0, 0, z0), V(x1, 0, z0), V(x1, 0, z1), V(x0, 0, z1), c);
        }
    // side walls
    for (int side = 0; side < 2; ++side) {
        float x = side == 0 ? -HW : HW;
        for (int j = 0; j < 16; ++j)
            for (int h = 0; h < 4; ++h) {
                float z0 = ZF - j * .5f, z1 = z0 - .5f, y0 = h * .8f, y1 = y0 + .8f;
                glm::vec3 c = ((j + h) & 1) ? (side ? TH.right1 : TH.left1) : (side ? TH.right2 : TH.left2);
                addQuad(sc, V(x, y0, z0), V(x, y0, z1), V(x, y1, z1), V(x, y1, z0), c);
            }
    }
    // back wall
    for (int i = 0; i < 6; ++i)
        for (int h = 0; h < 4; ++h) {
            float x0 = -HW + i, x1 = x0 + 1.f, y0 = h * .8f, y1 = y0 + .8f;
            glm::vec3 c = ((i + h) & 1) ? TH.back1 : TH.back2;
            addQuad(sc, V(x0, y0, ZB), V(x1, y0, ZB), V(x1, y1, ZB), V(x0, y1, ZB), c);
        }
    // ceiling (hidden automatically when the camera is above it)
    if (S.showCeiling)
        for (int i = 0; i < 6; ++i)
            for (int j = 0; j < 8; ++j) {
                float x0 = -HW + i, x1 = x0 + 1.f, z0 = ZF - j, z1 = z0 - 1.f;
                addQuad(sc, V(x0, H, z0), V(x1, H, z0), V(x1, H, z1), V(x0, H, z1), ((i + j) & 1) ? TH.ceil1 : TH.ceil2);
            }
    // entry platform with the sweet-spot marker
    addFloorGrid(sc, -4, 4, 4.6f, 10, 0.f, .5f, TH.envA, S.floorPattern ? TH.envB : TH.envA);

    // edges for the vanishing-point overlay: real (slid) and apparent (un-slid)
    auto reg = [&](glm::vec3 a, glm::vec3 b, int cls) {
        sc.edgesReal.push_back({ V(a.x, a.y, a.z), V(b.x, b.y, b.z), cls });
        sc.edgesApp.push_back({ a, b, cls });
    };
    reg({ -HW, 0, ZF }, { -HW, 0, ZB }, 0); reg({ HW, 0, ZF }, { HW, 0, ZB }, 1);
    reg({ -HW, H, ZF }, { -HW, H, ZB }, 2); reg({ HW, H, ZF }, { HW, H, ZB }, 3);

    // wall colliders (segments so slanted walls block correctly)
    auto wallSeg = [&](glm::vec3 p, glm::vec3 q) {
        glm::vec3 mn = glm::min(p, q) - glm::vec3(.2f, 0, .2f), mx = glm::max(p, q) + glm::vec3(.2f, 0, .2f);
        mn.y = 0.f; mx.y = 3.f; addCollider(sc, mn, mx, true);
    };
    for (int j = 0; j < 16; ++j) {
        float z0 = ZF - j * .5f, z1 = z0 - .5f;
        wallSeg(V(-HW, 1, z0), V(-HW, 1, z1)); wallSeg(V(HW, 1, z0), V(HW, 1, z1));
    }
    for (int i = 0; i < 6; ++i) wallSeg(V(-HW + i, 1, ZB), V(-HW + i + 1, 1, ZB));

    // Two people with the SAME true size. Their APPARENT foot positions share the same depth;
    // ray sliding pushes one far away (k>1) and pulls the other close (k<1).
    // scale(t) = S * kt / k0  ->  apparent size S/k0 at t=0, true size S at t=1.
    float w = tm * 0.9f;
    float xs[2] = { -1.7f + .9f * std::sin(w), 1.7f - .9f * std::sin(w) };
    glm::vec3 cols[2] = { TH.person1, TH.person2 };
    for (int p = 0; p < 2; ++p) {
        glm::vec3 A(xs[p], 0.f, -3.5f);
        float k0 = amesK(S, A), kt = 1.f + (k0 - 1.f) * t;
        addPerson(sc, slideV(E, A, k0, t), (p == 0 ? S.figureA : S.figureB) * kt / k0, cols[p], S.animate ? 25.f * std::sin(tm * 3.f + p * 3.14159f) : 0.f);
    }
    sc.shadowPlane = planeFrom3(V(0, 0, 0), V(1, 0, 0), V(0, 0, -1));
}

// ---------------------------------------------------------------- Penrose triangle
inline void buildPenrose(Scene& sc, const AppState& S, float tm)
{
    const SceneMeta& m = sceneMeta(SCENE_PENROSE);
    const glm::vec3 E = m.E, C(0, 1.9f, -1.f);
    const float t = S.revealT, R = 1.6f, r = .85f, zf = C.z + .2f, zb = C.z - .2f;
    glm::mat4 RM = objRot(S, m.pivot, S.autoRotate ? tm * S.autoRotSpeed : 0.f);
    glm::vec3 O[3], In[3];
    for (int i = 0; i < 3; ++i) {
        float a = glm::radians(90.f + 120.f * i);
        glm::vec3 d(std::cos(a), std::sin(a), 0);
        O[i] = C + R * d; In[i] = C + r * d;
    }
    // k at the start / end of each bar. Joints 1 and 2 match (k equal), joint 0 does NOT:
    // bar 2 ends far behind where bar 0 starts, yet both land on the same screen position.
    const float ks[3] = { 1.0f, 1.4f, 1.8f }, ke[3] = { 1.4f, 1.8f, 2.2f };
    const glm::vec3 cols[3] = { { .95f, .40f, .15f }, { .20f, .70f, .95f }, { .95f, .80f, .20f } };
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3;
        glm::vec3 af[4] = { { O[i].x, O[i].y, zf }, { O[j].x, O[j].y, zf }, { In[j].x, In[j].y, zf }, { In[i].x, In[i].y, zf } };
        float kk[4] = { ks[i], ke[i], ke[i], ks[i] };
        glm::vec3 c[8];
        for (int n = 0; n < 4; ++n) {
            glm::vec3 ab = af[n]; ab.z = zb;
            float kn = S.illusionOn ? kk[n] : 1.f;
            c[n] = glm::vec3(RM * glm::vec4(slideV(E, af[n], kn, t), 1.f));
            c[n + 4] = glm::vec3(RM * glm::vec4(slideV(E, ab, kn, t), 1.f));
        }
        addHexa(sc, c, cols[i], true, true);
        sc.edgesReal.push_back({ c[0], c[1], i });
        sc.edgesApp.push_back({ af[0], af[1], i });
    }
    envFloor(sc, S, 1.f);
}

// ---------------------------------------------------------------- Ponzo
inline void buildPonzo(Scene& sc, const AppState& S)
{
    const float zN = 5.f, zF = -14.f, g0 = 1.4f, conv = glm::clamp(S.ponzoConv, 0.f, 0.7f), L = 1.2f;
    auto half = [&](float z) { return g0 * (1.f - conv * (zN - z) / (zN - zF)); };
    envFloor(sc, S, 2.f);
    for (int sg = -1; sg <= 1; sg += 2) {
        glm::vec3 a(sg * half(zN), .05f, zN), b(sg * half(zF), .05f, zF);
        addBar(sc, a, b, .12f, glm::vec3(.78f, .78f, .82f), true);
        sc.edgesReal.push_back({ a, b, sg < 0 ? 0 : 1 });
    }
    for (float z = zN; z >= zF; z -= 1.f)
        addBar(sc, { -half(z) - .3f, .02f, z }, { half(z) + .3f, .02f, z }, .08f, glm::vec3(.45f, .30f, .18f));
    const float zb[2] = { 1.f, -9.f };
    const glm::vec3 col[2] = { { .95f, .25f, .20f }, { .20f, .55f, .95f } };
    const char* name[2] = { "Near bar", "Far bar" };
    for (int i = 0; i < 2; ++i) {
        glm::vec3 a(-L / 2, .14f, zb[i]), b(L / 2, .14f, zb[i]);
        addBar(sc, a, b, .16f, col[i], true);
        sc.measures.push_back({ a, b, name[i] });
    }
}

// ---------------------------------------------------------------- Rotating trapezoid window
inline void buildWindow(Scene& sc, const AppState& S, float tm)
{
    const SceneMeta& m = sceneMeta(SCENE_WINDOW);
    glm::mat4 RM = objRot(S, m.pivot, tm * S.windowSpeed);
    auto W = [&](float x, float y, float z) { return glm::vec3(RM * glm::vec4(m.pivot + glm::vec3(x, y, z), 1.f)); };
    const float hR = 1.0f, hL = hR * S.trapRatio, b = .14f, d = .07f;
    auto h = [&](float x) { return hL + (hR - hL) * ((x + 1.f) * .5f); };           // full height at x
    glm::vec2 o[4] = { { -1, -h(-1) / 2 }, { 1, -h(1) / 2 }, { 1, h(1) / 2 }, { -1, h(-1) / 2 } };
    float xi0 = -1 + b, xi1 = 1 - b;
    glm::vec2 in[4] = { { xi0, -(h(xi0) / 2 - b) }, { xi1, -(h(xi1) / 2 - b) }, { xi1, h(xi1) / 2 - b }, { xi0, h(xi0) / 2 - b } };
    for (int s = 0; s < 4; ++s) {
        int n = (s + 1) % 4;
        glm::vec3 c[8] = { W(o[s].x, o[s].y, d), W(o[n].x, o[n].y, d), W(in[n].x, in[n].y, d), W(in[s].x, in[s].y, d),
                           W(o[s].x, o[s].y, -d), W(o[n].x, o[n].y, -d), W(in[n].x, in[n].y, -d), W(in[s].x, in[s].y, -d) };
        addHexa(sc, c, glm::vec3(.90f, .75f, .25f), true);
        sc.edgesReal.push_back({ W(o[s].x, o[s].y, d), W(o[n].x, o[n].y, d), s });
    }
    addQuad(sc, W(in[0].x, in[0].y, 0), W(in[1].x, in[1].y, 0), W(in[2].x, in[2].y, 0), W(in[3].x, in[3].y, 0), glm::vec3(.15f, .25f, .40f), true);
    float xm = 0.f;                                                                   // cross bars
    addBar(sc, W(xm, -(h(xm) / 2 - b), 0), W(xm, h(xm) / 2 - b, 0), .07f, glm::vec3(.60f, .40f, .20f), true);
    addBar(sc, W(in[0].x, 0, 0), W(in[1].x, 0, 0), .07f, glm::vec3(.60f, .40f, .20f), true);
    addBar(sc, glm::vec3(m.pivot.x, 0.f, m.pivot.z), glm::vec3(m.pivot.x, m.pivot.y - hL / 2 - .05f, m.pivot.z), .10f, glm::vec3(.5f, .5f, .55f), true, true);
    envFloor(sc, S, 1.f);
}

// ---------------------------------------------------------------- Necker cube
inline void buildNecker(Scene& sc, const AppState& S, float tm)
{
    const SceneMeta& m = sceneMeta(SCENE_NECKER);
    glm::mat4 RM = objRot(S, m.pivot, 35.f + (S.autoRotate ? tm * S.autoRotSpeed : 0.f));
    RM = RM * glm::rotate(glm::mat4(1.f), glm::radians(25.f), glm::vec3(1, 0, 0));
    const float h = .8f;
    glm::vec3 P[8];
    for (int i = 0; i < 8; ++i) {
        glm::vec3 l((i & 1) ? h : -h, (i & 2) ? h : -h, (i & 4) ? h : -h);
        P[i] = glm::vec3(RM * glm::vec4(m.pivot + l, 1.f));
    }
    glm::vec3 mn = P[0], mx = P[0];
    for (int i = 0; i < 8; ++i) {
        addSphere(sc, P[i], glm::vec3(.07f), glm::vec3(.85f), true, 8, 6);
        mn = glm::min(mn, P[i]); mx = glm::max(mx, P[i]);
    }
    for (int i = 0; i < 8; ++i)
        for (int axis = 0; axis < 3; ++axis) {
            int j = i ^ (1 << axis);
            if (j > i) {
                addBar(sc, P[i], P[j], .05f, glm::vec3(.95f), true);
                sc.edgesReal.push_back({ P[i], P[j], axis });
            }
        }
    addCollider(sc, mn, mx);
    envFloor(sc, S, 1.f);
}

// ---------------------------------------------------------------- 3D transform showcase (from the original code)
inline void buildTransform(Scene& sc, const AppState& S, float tm)
{
    envFloor(sc, S, 1.f);
    float ax = 0, ay = 0, az = 0;
    if (S.animate && S.tfTranslate) { ax = S.tfAmp * std::sin(tm); ay = .45f * std::sin(tm * 1.7f); az = .30f * std::cos(tm); }
    glm::vec3 pos(S.tfOffX + ax, 1.45f + S.tfOffY + ay, -4.2f + S.tfOffZ + az);
    glm::vec3 rot(S.tfRot);
    rot += glm::vec3(S.manualRot[0], S.manualRot[1], S.manualRot[2]);
    if (S.animate && S.tfRotateAxes) { rot.x += tm * 55.f; rot.y += tm * 80.f; rot.z += tm * 38.f; }
    float sc0 = S.tfScale * ((S.animate && S.tfPulse) ? 1.f + .22f * std::sin(tm * 2.2f) : 1.f);
    auto cube = [&](glm::vec3 p, float s, glm::vec3 col, glm::vec3 r) {
        glm::mat4 M = glm::translate(glm::mat4(1.f), p);
        M = glm::rotate(M, glm::radians(r.x), glm::vec3(1, 0, 0));
        M = glm::rotate(M, glm::radians(r.y), glm::vec3(0, 1, 0));
        M = glm::rotate(M, glm::radians(r.z), glm::vec3(0, 0, 1));
        M = glm::scale(M, glm::vec3(s));
        addBoxM(sc, M, col, true);
    };
    cube(pos, sc0, { .05f, .82f, 1.f }, rot);
    cube(pos + glm::vec3(-2.f, -.35f, 0), .58f, { 1.f, .35f, .22f }, { 0, -rot.y * .65f, rot.z * .35f });
    cube(pos + glm::vec3(2.f, .35f, 0), .82f, { .35f, 1.f, .48f }, { rot.x * .45f, rot.y * .35f, 0 });
}

// ---------------------------------------------------------------- top level
inline void buildScene(Scene& sc, const AppState& S, float tm, bool aligned)
{
    sc.clear();
    switch (S.scene) {
    case SCENE_AMES: buildAmes(sc, S, tm); break;
    case SCENE_PENROSE: buildPenrose(sc, S, tm); break;
    case SCENE_PONZO: buildPonzo(sc, S); break;
    case SCENE_WINDOW: buildWindow(sc, S, tm); break;
    case SCENE_NECKER: buildNecker(sc, S, tm); break;
    default: buildTransform(sc, S, tm); break;
    }
    // sweet-spot floor marker (turns green when aligned)
    const glm::vec3 E = sceneMeta(S.scene).E;
    addDisc(sc, { E.x, .010f, E.z }, .38f, aligned ? glm::vec3(.15f, .90f, .30f) : glm::vec3(.95f, .75f, .10f));
    addDisc(sc, { E.x, .014f, E.z }, .26f, glm::vec3(.08f, .08f, .10f));
    addDisc(sc, { E.x, .018f, E.z }, .06f, aligned ? glm::vec3(.15f, .90f, .30f) : glm::vec3(.95f, .75f, .10f));
    if (S.showLightBulb && S.lighting) addSphere(sc, S.lightPos, glm::vec3(.14f), glm::vec3(1.f, 1.f, .6f), false, 10, 6);
}

// ===========================================================================
// 5. OVERLAY (DDA lines, vanishing points, peephole)
// ===========================================================================

// Overlay.h - 2D overlays drawn on top of the 3D view with ImGui's draw list.
//  * Liang-Barsky clipping + our own DDA line routine (syllabus: line drawing algorithms)
//  * vanishing points from homogeneous directions (w = 0)
//  * peephole frame (dark surround) to make the illusion more convincing on a monitor

inline bool toScreen(const glm::mat4& VP, const glm::vec3& p, float W, float H, ImVec2& out)
{
    glm::vec4 c = VP * glm::vec4(p, 1.f);
    if (c.w <= 1e-4f) return false;                               // behind the camera
    out = ImVec2((c.x / c.w * .5f + .5f) * W, (1.f - (c.y / c.w * .5f + .5f)) * H);
    return true;
}

// Vanishing point of direction d = projection of the point at infinity (d, 0).
// Returns false when it is itself at infinity (parallel projection, or d parallel to the image plane).
inline bool vanishingPoint(const glm::mat4& VP, glm::vec3 d, float W, float H, ImVec2& out)
{
    d = glm::normalize(d);
    glm::vec4 c = VP * glm::vec4(d, 0.f);
    if (std::fabs(c.w) < 1e-5f) return false;
    out = ImVec2((c.x / c.w * .5f + .5f) * W, (1.f - (c.y / c.w * .5f + .5f)) * H);
    return true;
}

inline bool clipLine(float& x0, float& y0, float& x1, float& y1, float W, float H)
{
    float dx = x1 - x0, dy = y1 - y0, t0 = 0.f, t1 = 1.f;
    auto clip = [&](float p, float q) {
        if (std::fabs(p) < 1e-9f) return q >= 0.f;
        float r = q / p;
        if (p < 0) { if (r > t1) return false; if (r > t0) t0 = r; }
        else { if (r < t0) return false; if (r < t1) t1 = r; }
        return true;
    };
    if (clip(-dx, x0) && clip(dx, W - x0) && clip(-dy, y0) && clip(dy, H - y0)) {
        float nx0 = x0 + t0 * dx, ny0 = y0 + t0 * dy, nx1 = x0 + t1 * dx, ny1 = y0 + t1 * dy;
        x0 = nx0; y0 = ny0; x1 = nx1; y1 = ny1;
        return true;
    }
    return false;
}

// DDA: step along the major axis one pixel at a time, incrementing the other coordinate by the slope.
inline void ddaLine(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 col, float W, float H, bool dashed = false)
{
    if (!clipLine(x0, y0, x1, y1, W, H)) return;
    float dx = x1 - x0, dy = y1 - y0;
    int steps = (int)std::ceil(std::max(std::fabs(dx), std::fabs(dy)));
    if (steps < 1) return;
    float xi = dx / steps, yi = dy / steps, x = x0, y = y0;
    for (int i = 0; i <= steps; ++i, x += xi, y += yi) {
        if (dashed && ((i / 7) & 1)) continue;
        dl->AddRectFilled(ImVec2(x - .75f, y - .75f), ImVec2(x + .75f, y + .75f), col);
    }
}

// Red: lines/VPs of the REAL (true) edges. Green dashed: lines/VPs of the APPARENT shape.
// The image is identical, but each real edge's vanishing point sits at a different place than the apparent one.
inline void drawVanishingOverlay(ImDrawList* dl, const Scene& sc, const glm::mat4& VPm, float W, float H, int& infinityCount)
{
    infinityCount = 0;
    auto handle = [&](const std::vector<Edge>& edges, ImU32 col, bool dashed) {
        for (const Edge& e : edges) {
            ImVec2 pa, pb, vp;
            if (!toScreen(VPm, e.a, W, H, pa) || !toScreen(VPm, e.b, W, H, pb)) continue;
            ddaLine(dl, pa.x, pa.y, pb.x, pb.y, col, W, H);
            if (!vanishingPoint(VPm, e.b - e.a, W, H, vp)) { ++infinityCount; continue; }
            float da = (pa.x - vp.x) * (pa.x - vp.x) + (pa.y - vp.y) * (pa.y - vp.y);
            float db = (pb.x - vp.x) * (pb.x - vp.x) + (pb.y - vp.y) * (pb.y - vp.y);
            ImVec2 from = da < db ? pa : pb;
            ddaLine(dl, from.x, from.y, vp.x, vp.y, col, W, H, dashed);
            if (vp.x > -50 && vp.x < W + 50 && vp.y > -50 && vp.y < H + 50) dl->AddCircle(vp, dashed ? 9.f : 6.f, col, 20, 2.f);
        }
    };
    handle(sc.edgesApp, IM_COL32(60, 255, 120, 255), true);
    handle(sc.edgesReal, IM_COL32(255, 70, 60, 255), false);
}

inline void drawPeephole(ImDrawList* dl, float W, float H)
{
    float hw = W * .30f, hh = H * .36f, cx = W * .5f, cy = H * .5f;
    ImU32 c = IM_COL32(4, 4, 7, 240);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, cy - hh), c);
    dl->AddRectFilled(ImVec2(0, cy + hh), ImVec2(W, H), c);
    dl->AddRectFilled(ImVec2(0, cy - hh), ImVec2(cx - hw, cy + hh), c);
    dl->AddRectFilled(ImVec2(cx + hw, cy - hh), ImVec2(W, cy + hh), c);
    dl->AddRect(ImVec2(cx - hw, cy - hh), ImVec2(cx + hw, cy + hh), IM_COL32(120, 120, 130, 255), 0.f, 0, 3.f);
}

// ===========================================================================
// 6. AUDIO
// ===========================================================================

// ===========================================================================
// AUDIO - non-blocking sound effects.
//  * If "miniaudio.h" (https://github.com/mackron/miniaudio, single header) is next to main.cpp,
//    chime / whoosh / click / ambient drone are synthesised in code and mixed on the audio thread.
//  * Otherwise on Windows a short-lived worker thread plays Beep() tones, so the render loop never blocks.
// ===========================================================================
enum Sfx { SFX_CHIME = 0, SFX_WHOOSH, SFX_CLICK, SFX_COUNT };

#if defined(__has_include)
#if __has_include("miniaudio.h")
#define ILLUSIONLAB_MINIAUDIO 1
#endif
#endif

#ifdef ILLUSIONLAB_MINIAUDIO
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

struct AudioSystem {
    const char* backend = "miniaudio";
    ma_device device{};
    bool ok = false;
    std::mutex mtx;
    std::vector<float> bank[SFX_COUNT];
    struct Voice { const std::vector<float>* buf; size_t pos; float gain; };
    std::vector<Voice> voices;
    bool enabled = true, ambient = true;
    float master = 0.6f;
    double ph1 = 0, ph2 = 0, lfo = 0;
    static constexpr int SR = 44100;

    static void callback(ma_device* d, void* out, const void*, ma_uint32 frames) {
        static_cast<AudioSystem*>(d->pUserData)->mix(static_cast<float*>(out), frames);
    }

    void mix(float* out, ma_uint32 frames) {
        std::lock_guard<std::mutex> lk(mtx);
        const double TP = 6.283185307179586;
        for (ma_uint32 i = 0; i < frames; ++i) {
            float s = 0.f;
            if (enabled && ambient) {              // soft two-tone drone with slow tremolo
                ph1 += TP * 110.0 / SR; ph2 += TP * 164.8 / SR; lfo += TP * 0.15 / SR;
                s += (0.025f + 0.012f * (float)std::sin(lfo)) * ((float)std::sin(ph1) + 0.6f * (float)std::sin(ph2));
            }
            if (enabled)
                for (auto& v : voices)
                    if (v.pos < v.buf->size()) s += (*v.buf)[v.pos++] * v.gain;
            s *= master;
            out[i] = s > 1.f ? 1.f : (s < -1.f ? -1.f : s);
        }
        voices.erase(std::remove_if(voices.begin(), voices.end(),
                     [](const Voice& v) { return v.pos >= v.buf->size(); }), voices.end());
    }

    void synth() {
        const double TP = 6.283185307179586;
        bank[SFX_CHIME].resize((size_t)(SR * 0.9));                     // two bell-like notes
        for (size_t i = 0; i < bank[SFX_CHIME].size(); ++i) {
            double t = (double)i / SR;
            double s = (0.5 * std::sin(TP * 880 * t) + 0.25 * std::sin(TP * 1760 * t)) * std::exp(-5.0 * t);
            if (t > 0.12) { double u = t - 0.12; s += (0.45 * std::sin(TP * 1320 * u) + 0.2 * std::sin(TP * 2640 * u)) * std::exp(-5.0 * u); }
            bank[SFX_CHIME][i] = (float)(s * 0.5);
        }
        bank[SFX_WHOOSH].resize((size_t)(SR * 0.8));                    // low-passed noise, sweeping cut-off
        uint32_t rng = 12345; float y = 0.f;
        for (size_t i = 0; i < bank[SFX_WHOOSH].size(); ++i) {
            double t = (double)i / SR, x = std::sin(3.14159265 * t / 0.8), env = x * x;
            rng = rng * 1664525u + 1013904223u;
            float n = ((rng >> 8) & 0xFFFF) / 32768.f - 1.f;
            y += (float)(0.02 + 0.30 * env) * (n - y);
            bank[SFX_WHOOSH][i] = y * (float)env * 1.8f;
        }
        bank[SFX_CLICK].resize((size_t)(SR * 0.05));
        for (size_t i = 0; i < bank[SFX_CLICK].size(); ++i) {
            double t = (double)i / SR;
            bank[SFX_CLICK][i] = (float)(std::sin(TP * 1800 * t) * std::exp(-120.0 * t) * 0.4);
        }
    }

    void init() {
        synth();
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 1;
        cfg.sampleRate = SR;
        cfg.dataCallback = callback;
        cfg.pUserData = this;
        if (ma_device_init(nullptr, &cfg, &device) != MA_SUCCESS) return;   // no audio device: stay silent
        if (ma_device_start(&device) != MA_SUCCESS) { ma_device_uninit(&device); return; }
        ok = true;
    }
    void play(Sfx s, float gain = 1.f) {
        if (!ok || !enabled) return;
        std::lock_guard<std::mutex> lk(mtx);
        if (voices.size() < 16) voices.push_back({ &bank[s], 0, gain });
    }
    void shutdown() { if (ok) { ma_device_uninit(&device); ok = false; } }
};

#else   // ---------------------------------------------------------------- fallback (no miniaudio.h)

struct AudioSystem {
    const char* backend = "Beep fallback (add miniaudio.h for the full sound set)";
    bool ok = true, enabled = true, ambient = true;
    float master = 0.6f;
    std::atomic<bool> busy{ false };
    void init() {}
    void shutdown() {}
    void play(Sfx s, float = 1.f) {
        if (!enabled) return;
#ifdef _WIN32
        if (busy.exchange(true)) return;               // never queue up more than one tone sequence
        std::thread([this, s]() {
            if (s == SFX_CHIME) { Beep(1046, 90); Beep(1568, 140); }
            else if (s == SFX_WHOOSH) { for (int f = 300; f <= 1100; f += 160) Beep(f, 25); }
            else Beep(1800, 25);
            busy = false;
        }).detach();
#else
        (void)s;                                       // silent on other platforms
#endif
    }
};
#endif

static AudioSystem g_audio;

// ===========================================================================
// APPLICATION
// ===========================================================================
static AppState S;
static FPCamera cam;
static Scene scene;
static float animTime = 0.f;

static bool looking = false, firstMouse = true, pickRequested = false, screenshotRequested = false;
static double lastX = 0, lastY = 0, pickX = 0, pickY = 0;
static std::vector<glm::vec3> measurePts;
static int screenshotCount = 0, galleryIndex = 0;
static std::string shotName;
static float keyboardLookSpeed = 65.f;
static int cameraSpeedPreset = 1;
static int camAnimDir = 0;                        // +1 playing camera reveal, -1 reversing, 0 idle
static int quizState = 0;                         // Ponzo quiz: 0 asking, 1 answered
static bool quizGuessEqual = false;

struct Tour { bool active = false; float time = 0, prevLocal = 0; int seg = -1; glm::vec3 startPos{ 0 }; float startYaw = 0, startPitch = 0; };
static Tour tour;

// ------------------------------------------------------------------ shaders
static const char* VS = R"(
#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNf;
layout(location=2) in vec3 aNs;
layout(location=3) in vec3 aCol;
uniform mat4 uView, uProj, uShadow;
uniform bool uShadowPass, uSmooth;
out vec3 vPos; out vec3 vN; out vec3 vCol;
void main(){
    vec4 wp = vec4(aPos, 1.0);
    if (uShadowPass) wp = uShadow * wp;     // planar projected shadow
    vPos = aPos; vN = uSmooth ? aNs : aNf; vCol = aCol;
    gl_Position = uProj * uView * wp;
}
)";

static const char* FS = R"(
#version 330 core
in vec3 vPos; in vec3 vN; in vec3 vCol;
out vec4 FragColor;
uniform bool uShadowPass, uLighting, uToon, uFog, uUseMat, uTexture;
uniform float uShadowAlpha, uAmbient, uSpec, uShin, uLightI, uDirI, uFogDensity;
uniform vec3 uCamPos, uLightPos, uDirDir, uFogColor, uMatColor;
void main(){
    if (uShadowPass) { FragColor = vec4(0.0, 0.0, 0.0, uShadowAlpha); return; }
    vec3 base = uUseMat ? uMatColor : vCol;
    if (uTexture) base *= 0.96 + 0.04 * sin(vPos.x * 17.0) * sin(vPos.z * 13.0);   // subtle plaster noise
    vec3 col = base;                                                 // unlit: flat albedo, NOT black
    if (uLighting) {
        vec3 N = normalize(vN), V = normalize(uCamPos - vPos);
        if (dot(N, V) < 0.0) N = -N;                                 // two-sided lighting
        vec3 Lv = uLightPos - vPos; float d = length(Lv); vec3 L = Lv / d;
        float att  = 1.0 / (1.0 + 0.012 * d * d);
        float diff = max(dot(N, L), 0.0);
        float dir  = max(dot(N, -normalize(uDirDir)), 0.0);
        if (uToon) { diff = floor(diff * 4.0) / 4.0; dir = floor(dir * 4.0) / 4.0; }
        float spec = diff > 0.0 ? pow(max(dot(N, normalize(L + V)), 0.0), uShin) * uSpec : 0.0;
        col = base * (uAmbient + uLightI * diff * att + uDirI * dir) + vec3(spec * uLightI * att);
    }
    if (uFog) {
        float d = length(uCamPos - vPos);
        col = mix(col, uFogColor, clamp(1.0 - exp(-uFogDensity * uFogDensity * d * d), 0.0, 1.0));
    }
    FragColor = vec4(col, 1.0);
}
)";

static GLuint compile(GLenum type, const char* src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[1024]; glGetShaderInfoLog(s, 1024, nullptr, log); std::cerr << "Shader error:\n" << log << std::endl; }
    return s;
}

// ------------------------------------------------------------------ input callbacks
static void cursorCb(GLFWwindow*, double x, double y)
{
    if (!looking) return;
    if (firstMouse) { lastX = x; lastY = y; firstMouse = false; }
    if (!tour.active && S.camReveal < 0.001f) cam.look((float)(x - lastX), (float)(lastY - y));
    lastX = x; lastY = y;
}

static void mouseButtonCb(GLFWwindow* w, int button, int action, int)
{
    bool ui = ImGui::GetIO().WantCaptureMouse;
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {              // hold right mouse button to look around
        if (action == GLFW_PRESS && !ui) { looking = true; firstMouse = true; glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_DISABLED); }
        else if (action == GLFW_RELEASE && looking) { looking = false; glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_NORMAL); }
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && !ui && S.measureMode) {
        glfwGetCursorPos(w, &pickX, &pickY);
        pickRequested = true;
    }
}

static void scrollCb(GLFWwindow*, double, double dy)
{
    if (ImGui::GetIO().WantCaptureMouse) return;
    S.fov = glm::clamp(S.fov - (float)dy * 2.5f, 25.f, 100.f);
}

static bool keyOnce(GLFWwindow* w, int key)
{
    static bool prev[GLFW_KEY_LAST + 1] = {};
    bool now = glfwGetKey(w, key) == GLFW_PRESS, fire = now && !prev[key];
    prev[key] = now;
    return fire;
}

static float smooth01(float x) { x = glm::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }

static void snapToSweetSpot()
{
    const SceneMeta& m = sceneMeta(S.scene);
    cam.pos = m.E;
    cam.lookAtPoint(m.target);
    camAnimDir = 0; S.camReveal = 0.f;
}

static void setScene(int id)
{
    S.scene = glm::clamp(id, 0, (int)SCENE_COUNT - 1);
    S.revealT = 0; S.camReveal = 0; S.objYaw = S.objPitch = 0;
    measurePts.clear(); quizState = 0;
    snapToSweetSpot();
    g_audio.play(SFX_CLICK);
}

// Demo presets (B key / combo box): same four names as the original project.
static void applyPreset(int p)
{
    S.demoPreset = p;
    S.revealT = 0; S.illusionOn = true; S.lighting = true; S.animPreset = 1; S.animSpeed = 1.f;
    S.amesKLeft = 1.35f; S.amesKRight = 0.72f; S.figureA = S.figureB = 0.85f;
    S.colorTheme = 0; S.lightLevel = 1; S.animate = true; S.showCeiling = true;
    S.lightPos = glm::vec3(0.f, 6.f, 5.f); S.shadingMode = 0; S.fogEnabled = false; S.fogDensity = 0.035f;
    switch (p) {
    case 1: S.amesKLeft = 1.6f; S.amesKRight = 0.6f; S.colorTheme = 2; S.lightLevel = 2; S.animate = false; break;   // strong contrast
    case 2: S.illusionOn = false; S.colorTheme = 1; S.animate = false; S.showCeiling = false; break;                // equal-size comparison
    case 3: S.amesKLeft = 1.5f; S.amesKRight = 0.65f; S.colorTheme = 2; S.lightLevel = 2; S.animPreset = 2; S.animSpeed = 1.8f; S.showCeiling = false; break;
    default: break;
    }
}

// ------------------------------------------------------------------ save / load settings (name value pairs)
struct Setting { const char* name; int type; void* p; };   // type: 0 float, 1 int, 2 bool
static std::vector<Setting> settingsTable()
{
    return {
        { "scene", 1, &S.scene }, { "colorTheme", 1, &S.colorTheme }, { "lightLevel", 1, &S.lightLevel }, { "shadingMode", 1, &S.shadingMode },
        { "fogEnabled", 2, &S.fogEnabled }, { "fogDensity", 0, &S.fogDensity },
        { "lightX", 0, &S.lightPos.x }, { "lightY", 0, &S.lightPos.y }, { "lightZ", 0, &S.lightPos.z },
        { "materialEditor", 2, &S.materialEditor }, { "matR", 0, &S.materialColor[0] }, { "matG", 0, &S.materialColor[1] }, { "matB", 0, &S.materialColor[2] },
        { "shininess", 0, &S.shininess }, { "specular", 0, &S.specular },
        { "lightAnim", 2, &S.lightAnim }, { "lightAnimRadius", 0, &S.lightAnimRadius }, { "lightAnimSpeed", 0, &S.lightAnimSpeed },
        { "rotX", 0, &S.manualRot[0] }, { "rotY", 0, &S.manualRot[1] }, { "rotZ", 0, &S.manualRot[2] },
        { "fov", 0, &S.fov }, { "projType", 1, &S.projType }, { "kLeft", 0, &S.amesKLeft }, { "kRight", 0, &S.amesKRight },
        { "figureA", 0, &S.figureA }, { "figureB", 0, &S.figureB }, { "tolPos", 0, &S.tolPos }, { "tolAng", 0, &S.tolAng },
        { "shadows", 2, &S.shadows }, { "shadowAlpha", 0, &S.shadowAlpha }, { "illusionOn", 2, &S.illusionOn },
    };
}

static void saveUserSettings()
{
    std::ofstream out("IllusionLab3D_settings.txt");
    if (!out) { std::cout << "Could not save settings file.\n"; return; }
    for (const Setting& s : settingsTable()) {
        out << s.name << ' ';
        if (s.type == 0) out << *(float*)s.p; else if (s.type == 1) out << *(int*)s.p; else out << (int)*(bool*)s.p;
        out << '\n';
    }
    std::cout << "Settings saved to IllusionLab3D_settings.txt\n";
}

static void loadUserSettings()
{
    std::ifstream in("IllusionLab3D_settings.txt");
    if (!in) { std::cout << "Settings file not found. Save settings first.\n"; return; }
    std::vector<Setting> table = settingsTable();
    std::string key; double val;
    while (in >> key >> val)
        for (const Setting& s : table)
            if (key == s.name) {
                if (s.type == 0) *(float*)s.p = (float)val; else if (s.type == 1) *(int*)s.p = (int)val; else *(bool*)s.p = val != 0.0;
            }
    S.scene = glm::clamp(S.scene, 0, (int)SCENE_COUNT - 1);
    S.colorTheme = glm::clamp(S.colorTheme, 0, 2); S.lightLevel = glm::clamp(S.lightLevel, 0, 2);
    S.shadingMode = glm::clamp(S.shadingMode, 0, 1); S.projType = glm::clamp(S.projType, 0, 2);
    S.fogDensity = glm::clamp(S.fogDensity, 0.005f, 0.12f); S.shininess = glm::clamp(S.shininess, 2.f, 128.f);
    S.fov = glm::clamp(S.fov, 25.f, 100.f);
    snapToSweetSpot();
    std::cout << "Settings loaded from IllusionLab3D_settings.txt\n";
}

// ------------------------------------------------------------------ keyboard
static void processInput(GLFWwindow* w, float dt)
{
    if (glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS) glfwSetWindowShouldClose(w, true);
    if (ImGui::GetIO().WantTextInput) return;

    bool locked = tour.active || S.camReveal > 0.001f;
    if (!locked) {
        float spd = S.walkSpeed * (glfwGetKey(w, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ? 0.25f : 1.f) * dt;
        glm::vec3 f = cam.front(), r = cam.right();
        if (!S.flyMode) { f.y = 0; if (glm::length(f) > 1e-4f) f = glm::normalize(f); }
        glm::vec3 mv(0);
        if (glfwGetKey(w, GLFW_KEY_W) == GLFW_PRESS) mv += f;
        if (glfwGetKey(w, GLFW_KEY_S) == GLFW_PRESS) mv -= f;
        if (glfwGetKey(w, GLFW_KEY_D) == GLFW_PRESS) mv += r;
        if (glfwGetKey(w, GLFW_KEY_A) == GLFW_PRESS) mv -= r;
        if (S.flyMode) {
            if (glfwGetKey(w, GLFW_KEY_SPACE) == GLFW_PRESS) mv.y += 1;
            if (glfwGetKey(w, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS) mv.y -= 1;
        }
        cam.pos += mv * spd;
        if (!S.flyMode) cam.pos.y = 1.6f;                                  // eye height
        else cam.pos.y = glm::clamp(cam.pos.y, 0.3f, 14.f);
        resolveCollisions(cam.pos, scene.colliders, 0.25f, S.propCollision);
        cam.pos.x = glm::clamp(cam.pos.x, -40.f, 40.f); cam.pos.z = glm::clamp(cam.pos.z, -40.f, 40.f);

        float ls = keyboardLookSpeed * dt / .12f;                           // arrow-key look
        if (glfwGetKey(w, GLFW_KEY_LEFT) == GLFW_PRESS) cam.look(-ls, 0);
        if (glfwGetKey(w, GLFW_KEY_RIGHT) == GLFW_PRESS) cam.look(ls, 0);
        if (glfwGetKey(w, GLFW_KEY_UP) == GLFW_PRESS) cam.look(0, ls);
        if (glfwGetKey(w, GLFW_KEY_DOWN) == GLFW_PRESS) cam.look(0, -ls);
        if (keyOnce(w, GLFW_KEY_R)) snapToSweetSpot();
    }
    auto click = [&]() { g_audio.play(SFX_CLICK); };
    if (keyOnce(w, GLFW_KEY_I)) { S.illusionOn = !S.illusionOn; click(); }
    if (keyOnce(w, GLFW_KEY_M)) { S.animate = !S.animate; click(); }
    if (keyOnce(w, GLFW_KEY_L)) { S.lighting = !S.lighting; click(); }
    if (keyOnce(w, GLFW_KEY_C)) { S.showCeiling = !S.showCeiling; click(); }
    if (keyOnce(w, GLFW_KEY_T)) { S.colorTheme = (S.colorTheme + 1) % 3; click(); }
    if (keyOnce(w, GLFW_KEY_O)) { S.lightLevel = (S.lightLevel + 1) % 3; click(); }
    if (keyOnce(w, GLFW_KEY_V)) { applyPreset(0); click(); }
    if (keyOnce(w, GLFW_KEY_B)) { applyPreset((S.demoPreset + 1) % 4); click(); }
    if (keyOnce(w, GLFW_KEY_P)) { static const float sp[3] = { 0.5f, 1.f, 1.8f }; S.animPreset = (S.animPreset + 1) % 3; S.animSpeed = sp[S.animPreset]; }
    if (keyOnce(w, GLFW_KEY_Q)) S.figureA = glm::max(0.40f, S.figureA - 0.05f);
    if (keyOnce(w, GLFW_KEY_E)) S.figureA = glm::min(1.40f, S.figureA + 0.05f);
    if (keyOnce(w, GLFW_KEY_Z)) S.figureB = glm::max(0.40f, S.figureB - 0.05f);
    if (keyOnce(w, GLFW_KEY_X)) S.figureB = glm::min(1.40f, S.figureB + 0.05f);
    if (keyOnce(w, GLFW_KEY_G)) S.wireframe = !S.wireframe;
    if (keyOnce(w, GLFW_KEY_H)) S.floorPattern = !S.floorPattern;
    if (keyOnce(w, GLFW_KEY_K)) screenshotRequested = true;
    if (keyOnce(w, GLFW_KEY_F)) cameraSpeedPreset = (cameraSpeedPreset + 1) % 3;
    if (glfwGetKey(w, GLFW_KEY_F1) == GLFW_PRESS) cameraSpeedPreset = 0;
    else if (glfwGetKey(w, GLFW_KEY_F2) == GLFW_PRESS) cameraSpeedPreset = 1;
    else if (glfwGetKey(w, GLFW_KEY_F3) == GLFW_PRESS) cameraSpeedPreset = 2;
    keyboardLookSpeed = cameraSpeedPreset == 0 ? 30.f : (cameraSpeedPreset == 1 ? 65.f : 110.f);
    if (keyOnce(w, GLFW_KEY_LEFT_BRACKET)) S.fov = glm::max(25.f, S.fov - 5.f);
    if (keyOnce(w, GLFW_KEY_RIGHT_BRACKET)) S.fov = glm::min(100.f, S.fov + 5.f);
    for (int i = 0; i < SCENE_COUNT; ++i)
        if (keyOnce(w, GLFW_KEY_1 + i) && !tour.active) setScene(i);
}

// Guided tour: for each of the 5 illusions go to the sweet spot, morph the geometry, then swing the camera.
static void updateTour(float dt)
{
    if (!tour.active) return;
    tour.time += dt;
    const float SEG = 12.f;
    int seg = (int)(tour.time / SEG);
    if (seg >= 5) { tour.active = false; S.revealT = 0; S.camReveal = 0; return; }
    float l = tour.time - seg * SEG;
    if (seg != tour.seg) {
        tour.seg = seg; S.scene = seg; S.revealT = 0; S.camReveal = 0; tour.prevLocal = 0;
        tour.startPos = cam.pos; tour.startYaw = cam.yaw; tour.startPitch = cam.pitch;
    }
    const SceneMeta& m = sceneMeta(seg);
    FPCamera goal; goal.pos = m.E; goal.lookAtPoint(m.target);
    float e = smooth01(l / 1.5f);
    cam.pos = glm::mix(tour.startPos, m.E, e);
    cam.yaw = glm::mix(tour.startYaw, goal.yaw, e);
    cam.pitch = glm::mix(tour.startPitch, goal.pitch, e);
    S.revealT = (seg <= 1) ? smooth01((l - 4.f) / 3.f) : 0.f;
    S.camReveal = smooth01((l - 9.f) / 3.f);
    if ((tour.prevLocal < 4.f && l >= 4.f && seg <= 1) || (tour.prevLocal < 9.f && l >= 9.f)) g_audio.play(SFX_WHOOSH);
    tour.prevLocal = l;
}

// Perspective / orthographic / oblique (orthographic matrix multiplied by a depth shear).
static glm::mat4 buildProjection(float aspect, float focusDist)
{
    const float zn = 0.05f, zf = 150.f;
    if (S.projType == 0) return glm::perspective(glm::radians(S.fov), aspect, zn, zf);
    float h = std::max(1.f, focusDist) * std::tan(glm::radians(S.fov) * .5f);
    glm::mat4 P = glm::ortho(-h * aspect, h * aspect, -h, h, zn, zf);
    if (S.projType == 1) return P;
    glm::mat4 Sh(1.f);
    float a = glm::radians(S.obliqueAngle);
    Sh[2][0] = -S.obliqueShear * std::cos(a);
    Sh[2][1] = -S.obliqueShear * std::sin(a);
    return P * Sh;
}

static void saveBMP(int w, int h, const std::string& name)
{
    std::vector<unsigned char> px((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream f(name, std::ios::binary);
    if (!f) { std::cerr << "Could not write " << name << std::endl; return; }
    unsigned pad = (4 - (w * 3) % 4) % 4, rowB = w * 3 + pad, dataSize = rowB * h, fileSize = 54 + dataSize;
    auto u16 = [&](unsigned short v) { char b[2] = { (char)(v & 255), (char)(v >> 8) }; f.write(b, 2); };
    auto u32 = [&](unsigned v) { char b[4] = { (char)(v & 255), (char)((v >> 8) & 255), (char)((v >> 16) & 255), (char)(v >> 24) }; f.write(b, 4); };
    f.put('B'); f.put('M'); u32(fileSize); u16(0); u16(0); u32(54); u32(40); u32(w); u32(h); u16(1); u16(24);
    u32(0); u32(dataSize); u32(2835); u32(2835); u32(0); u32(0);
    const char z[3] = { 0, 0, 0 };
    for (int r = 0; r < h; ++r) {
        for (int c = 0; c < w; ++c) { const unsigned char* p = &px[((size_t)r * w + c) * 3]; char bgr[3] = { (char)p[2], (char)p[1], (char)p[0] }; f.write(bgr, 3); }
        f.write(z, pad);
    }
    std::cout << "Saved " << name << std::endl;
}

static const char* kLearnTitle[SCENE_COUNT] = { "Ames Room", "Penrose Triangle", "Ponzo Illusion", "Rotating Trapezoid Window", "Necker Cube", "3D Transform Demo" };
static const char* kLearnText[SCENE_COUNT] = {
    "Ray sliding builds a slanted room whose image from the sweet spot is identical to a rectangular room. Two people of EQUAL true size look very different because one is much farther away.",
    "Three bars whose depths are chosen by ray sliding join up in the image from one viewpoint. Rotate the object or use the camera reveal to expose the depth gap at the open corner.",
    "Two bars of equal true length sit between converging rails. The measure panel shows equal true length but different on-screen length. Switch to orthographic to remove the depth cue.",
    "A trapezoid rotating at constant speed about its vertical axis; the longer edge is read as nearer, so the motion can look like a swing. Change speed and ratio.",
    "A wireframe cube has no depth cue, so its front face flips. Perspective, lighting and shadows resolve the ambiguity.",
    "Translation, rotation about X/Y/Z and scaling applied with model matrices; animation values vary over time with sin/cos." };

// ===========================================================================
int main(int argc, char** argv)
{
    // --autoshots : saves screenshots of every illusion (sweet spot / morph / reveal / vanishing points) and exits.
    const bool autoShots = argc > 1 && std::string(argv[1]) == "--autoshots";
    int autoFrame = 0;

    if (!glfwInit()) { std::cerr << "Failed to initialise GLFW\n"; return -1; }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    GLFWwindow* window = glfwCreateWindow(1280, 760, "IllusionLab 3D", nullptr, nullptr);
    if (!window) { std::cerr << "Failed to create window\n"; glfwTerminate(); return -1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) { std::cerr << "Failed to load GL\n"; return -1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    {   // style is set once, not every frame
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 9.f; st.ChildRounding = 7.f; st.FrameRounding = 5.f; st.GrabRounding = 5.f; st.ScrollbarRounding = 8.f;
        st.WindowPadding = ImVec2(14, 13); st.FramePadding = ImVec2(8, 5); st.ItemSpacing = ImVec2(8, 7);
        st.Colors[ImGuiCol_WindowBg] = ImVec4(.055f, .075f, .12f, .96f);
        st.Colors[ImGuiCol_Header] = ImVec4(.13f, .27f, .43f, 1.f);
        st.Colors[ImGuiCol_HeaderHovered] = ImVec4(.18f, .36f, .55f, 1.f);
        st.Colors[ImGuiCol_HeaderActive] = ImVec4(.20f, .42f, .64f, 1.f);
        st.Colors[ImGuiCol_Button] = ImVec4(.13f, .27f, .43f, 1.f);
        st.Colors[ImGuiCol_ButtonHovered] = ImVec4(.18f, .36f, .55f, 1.f);
        st.Colors[ImGuiCol_ButtonActive] = ImVec4(.20f, .42f, .64f, 1.f);
        st.Colors[ImGuiCol_SliderGrab] = ImVec4(.30f, .68f, .95f, 1.f);
        st.Colors[ImGuiCol_SliderGrabActive] = ImVec4(.45f, .78f, 1.f, 1.f);
        st.Colors[ImGuiCol_CheckMark] = ImVec4(.35f, .78f, .98f, 1.f);
    }
    // Our callbacks are installed first; ImGui then installs its own and chains to ours.
    glfwSetCursorPosCallback(window, cursorCb);
    glfwSetMouseButtonCallback(window, mouseButtonCb);
    glfwSetScrollCallback(window, scrollCb);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330 core");

    g_audio.init();

    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS), prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs); glLinkProgram(prog);
    glDeleteShader(vs); glDeleteShader(fs);
    auto U = [&](const char* n) { return glGetUniformLocation(prog, n); };
    GLint uView = U("uView"), uProj = U("uProj"), uShadow = U("uShadow"), uShadowPass = U("uShadowPass"), uSmooth = U("uSmooth"),
          uLighting = U("uLighting"), uShadowAlpha = U("uShadowAlpha"), uAmbient = U("uAmbient"), uSpec = U("uSpec"), uShin = U("uShin"),
          uLightI = U("uLightI"), uDirI = U("uDirI"), uCamPos = U("uCamPos"), uLightPos = U("uLightPos"), uDirDir = U("uDirDir"),
          uToon = U("uToon"), uFog = U("uFog"), uFogDensity = U("uFogDensity"), uFogColor = U("uFogColor"),
          uUseMat = U("uUseMat"), uMatColor = U("uMatColor"), uTexture = U("uTexture");

    GLuint vao, vbo;
    glGenVertexArrays(1, &vao); glGenBuffers(1, &vbo);
    glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER, vbo);
    for (int i = 0; i < 4; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(sizeof(float) * 3 * i));
    }
    glEnable(GL_DEPTH_TEST);

    snapToSweetSpot();
    bool wasAligned = false;
    float lastTime = (float)glfwGetTime(), fpsAcc = 0, fpsShown = 0, fpsMin = 1e9f; int fpsN = 0;
    float titleTimer = 0.f;
    glm::mat4 lastView(1), lastProj(1);
    const glm::vec3 clearCol(.06f, .06f, .09f);

    while (!glfwWindowShouldClose(window)) {
        float now = (float)glfwGetTime(), dt = std::min(now - lastTime, 0.1f);
        lastTime = now;
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();

        fpsAcc += dt; ++fpsN;                                             // frame-rate statistics for the report
        if (fpsAcc >= 1.f) { fpsShown = fpsN / fpsAcc; fpsMin = std::min(fpsMin, fpsShown); fpsAcc = 0; fpsN = 0; }

        int fbw, fbh; glfwGetFramebufferSize(window, &fbw, &fbh);
        if (fbh < 1) fbh = 1;
        const float aspect = (float)fbw / fbh;                            // follows the real window size
        const ImVec2 disp = ImGui::GetIO().DisplaySize;

        if (S.animate) animTime += dt * S.animSpeed;
        if (S.autoReveal && !tour.active) S.revealT = .5f - .5f * std::cos(now * .8f);
        if (camAnimDir != 0 && !tour.active) {                            // smooth camera reveal / return
            S.camReveal = glm::clamp(S.camReveal + camAnimDir * dt / 3.2f, 0.f, 1.f);
            if (S.camReveal <= 0.f || S.camReveal >= 1.f) camAnimDir = 0;
        }
        if (S.lightAnim) {                                                // orbiting light
            S.lightPos.x = S.lightAnimRadius * std::cos(now * S.lightAnimSpeed);
            S.lightPos.z = S.lightAnimRadius * std::sin(now * S.lightAnimSpeed);
            S.lightPos.y = 5.f + .65f * std::sin(now * S.lightAnimSpeed * .7f);
        }
        updateTour(dt);
        processInput(window, dt);

        if (autoShots) {                                    // 4 frames per step: set up, settle, settle, capture
            int step = autoFrame / 4, phase = autoFrame % 4, sc = step / 4, kind = step % 4;
            if (sc >= SCENE_COUNT) glfwSetWindowShouldClose(window, true);
            else {
                if (phase == 0) {
                    if (kind == 0) { setScene(sc); S.showVP = false; S.animate = false; }
                    if (kind == 1) S.revealT = (sc <= 1) ? 1.f : 0.f;
                    if (kind == 2) { S.revealT = (sc <= 1) ? 1.f : 0.f; S.camReveal = 1.f; }
                    if (kind == 3) { S.revealT = 0.f; S.camReveal = 0.f; S.showVP = true; }
                }
                if (phase == 3) {
                    static const char* kn[4] = { "sweetspot", "morph", "reveal", "vanishing" };
                    shotName = "shot_" + std::to_string(sc) + "_" + kn[kind] + ".bmp";
                    screenshotRequested = true;
                }
                ++autoFrame;
            }
        }

        // ---- sweet-spot alignment (position error + view-direction error)
        const SceneMeta& M = sceneMeta(S.scene);
        glm::vec3 desired = glm::normalize(M.target - M.E);
        float posErr = glm::length(cam.pos - M.E);
        float angErr = glm::degrees(std::acos(glm::clamp(glm::dot(cam.front(), desired), -1.f, 1.f)));
        bool aligned = S.camReveal < .001f && posErr < S.tolPos && angErr < S.tolAng && S.scene != SCENE_TRANSFORM;
        if (aligned && !wasAligned) g_audio.play(SFX_CHIME);
        wasAligned = aligned;
        g_audio.enabled = S.sound; g_audio.ambient = S.ambientSound; g_audio.master = S.volume;

        // ================================================================ UI
        auto CB = [&](const char* label, bool* v) { if (ImGui::Checkbox(label, v)) g_audio.play(SFX_CLICK); };
        const ImVec4 green(.25f, .95f, .45f, 1.f), amber(1.f, .70f, .25f, 1.f), cyan(.35f, .82f, 1.f, 1.f);
        ImGui::SetNextWindowSize(ImVec2(400, 730), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(15, 15), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("IllusionLab 3D | Control Panel")) {
            ImGui::TextColored(cyan, "ILLUSIONLAB 3D");
            ImGui::TextDisabled("Interactive Optical Illusion & 3D Scene Explorer");
            ImGui::Text("FPS %.0f  (lowest 1s average: %.0f)", fpsShown, fpsMin > 1e8f ? 0.f : fpsMin);
            ImGui::TextColored(S.illusionOn ? green : amber, "Mode: %s", S.illusionOn ? "Optical Illusion ON" : "Equal Size / k = 1");
            ImGui::SameLine();
            ImGui::TextColored(S.animate ? green : ImVec4(.85f, .55f, .55f, 1.f), "| Animation: %s", S.animate ? "ON" : "OFF");
            ImGui::TextDisabled("Lighting: %s   |   Ceiling: %s   |   Sound: %s", S.lighting ? "ON" : "OFF", S.showCeiling ? "ON" : "OFF", g_audio.backend);

            if (ImGui::CollapsingHeader("SCENE & SWEET SPOT", ImGuiTreeNodeFlags_DefaultOpen)) {
                int sc = S.scene;
                const char* names[SCENE_COUNT];
                for (int i = 0; i < SCENE_COUNT; ++i) names[i] = sceneMeta(i).name;
                if (ImGui::Combo("Illusion / scene", &sc, names, SCENE_COUNT) && !tour.active) setScene(sc);
                ImGui::TextWrapped("%s", M.caption);
                const char* demoNames[] = { "Classic Ames Room", "Strong Contrast", "Equal Size Comparison", "Animated Showcase" };
                int dp = S.demoPreset;
                if (ImGui::Combo("Demo preset (B)", &dp, demoNames, IM_ARRAYSIZE(demoNames))) { applyPreset(dp); g_audio.play(SFX_CLICK); }
                if (S.scene != SCENE_TRANSFORM) {
                    ImGui::Separator();
                    ImGui::Text("SWEET-SPOT ALIGNMENT");
                    if (S.camReveal > 0.001f) ImGui::TextColored(amber, "Camera reveal active - return to the sweet spot to align");
                    else if (aligned) ImGui::TextColored(green, "ALIGNED - you are at the sweet spot");
                    else ImGui::TextColored(amber, "NOT ALIGNED: %.2f m off, %.1f deg off", posErr, angErr);
                    ImGui::Text("Position error: %.3f m (limit %.2f)", posErr, S.tolPos);
                    ImGui::Text("Angle error: %.2f deg (limit %.1f)", angErr, S.tolAng);
                    ImGui::ProgressBar(1.f - std::min(posErr / 3.f, 1.f), ImVec2(-1, 0), "closeness");
                    ImGui::SliderFloat("Position tolerance (m)", &S.tolPos, .02f, .5f);
                    ImGui::SliderFloat("Angle tolerance (deg)", &S.tolAng, 1.f, 15.f);
                    if (ImGui::Button("Snap camera to sweet spot")) { if (!tour.active) snapToSweetSpot(); g_audio.play(SFX_CLICK); }
                    ImGui::SameLine(); CB("Peephole frame", &S.peephole);
                }
                if (ImGui::Button(tour.active ? "Stop guided tour" : "Start guided tour")) {
                    bool was = tour.active;
                    tour = Tour(); tour.active = !was;
                    if (was) { S.revealT = 0; S.camReveal = 0; }
                    g_audio.play(SFX_CLICK);
                }
                CB("Fly mode (Space / Ctrl)", &S.flyMode);
                CB("Prop collision", &S.propCollision);
                ImGui::SliderFloat("Walk speed", &S.walkSpeed, 1.f, 6.f);
            }

            if (ImGui::CollapsingHeader("REVEAL & RAY-SLIDING ENGINE", ImGuiTreeNodeFlags_DefaultOpen)) {
                bool morph = S.scene == SCENE_AMES || S.scene == SCENE_PENROSE;
                CB("Optical illusion mode (I)", &S.illusionOn);
                if (morph) {
                    ImGui::TextDisabled("V = E + k(A - E),  k(t) = 1 + (k - 1) t");
                    ImGui::SliderFloat("Geometry reveal t (eye fixed)", &S.revealT, 0.f, 1.f, "%.2f");
                    if (ImGui::IsItemActivated()) g_audio.play(SFX_WHOOSH);
                    ImGui::TextDisabled("0 = apparent layout | 1 = true geometry. The sweet-spot image never changes.");
                    CB("Auto-animate morph", &S.autoReveal);
                } else ImGui::TextDisabled("Geometry morph applies to the Ames room and Penrose triangle.");
                ImGui::SliderFloat("Camera reveal (to overhead / side)", &S.camReveal, 0.f, 1.f, "%.2f");
                if (ImGui::IsItemActivated()) { g_audio.play(SFX_WHOOSH); camAnimDir = 0; }
                if (ImGui::Button(camAnimDir > 0 ? "Camera reveal running..." : "Start camera reveal")) { camAnimDir = 1; g_audio.play(SFX_WHOOSH); }
                ImGui::SameLine();
                if (ImGui::Button("Return to sweet spot")) { camAnimDir = -1; g_audio.play(SFX_WHOOSH); }
                if (S.scene == SCENE_AMES) {
                    ImGui::SliderFloat("k (left back corner)", &S.amesKLeft, 1.f, 1.8f);
                    ImGui::SliderFloat("k (right back corner)", &S.amesKRight, .5f, 1.f);
                    if (ImGui::CollapsingHeader("FIGURE SIZE (true size)")) {
                        ImGui::SliderFloat("Left figure (Q/E)", &S.figureA, .4f, 1.4f);
                        ImGui::SliderFloat("Right figure (Z/X)", &S.figureB, .4f, 1.4f);
                    }
                    CB("Show ceiling (C)", &S.showCeiling);
                }
                if (S.scene == SCENE_PENROSE || S.scene == SCENE_NECKER) {
                    ImGui::SliderFloat("Rotate object (yaw)", &S.objYaw, -180.f, 180.f);
                    ImGui::SliderFloat("Rotate object (pitch)", &S.objPitch, -90.f, 90.f);
                    CB("Auto-rotate", &S.autoRotate);
                    ImGui::SliderFloat("Auto-rotate speed", &S.autoRotSpeed, 5.f, 120.f);
                }
                if (S.scene == SCENE_PONZO) ImGui::SliderFloat("Rail convergence", &S.ponzoConv, 0.f, .7f);
                if (S.scene == SCENE_WINDOW) {
                    ImGui::SliderFloat("Rotation speed (deg/s)", &S.windowSpeed, 0.f, 180.f);
                    ImGui::SliderFloat("Trapezoid ratio", &S.trapRatio, 1.f, 2.f);
                }
                CB("Animate (M)", &S.animate);
                ImGui::SliderFloat("Animation speed (P)", &S.animSpeed, .1f, 3.f);
            }

            if (ImGui::CollapsingHeader("PROJECTION & MATRIX INSPECTOR")) {
                const char* pn[] = { "Perspective", "Orthographic", "Oblique (sheared ortho)" };
                if (ImGui::Combo("Projection", &S.projType, pn, 3)) g_audio.play(SFX_CLICK);
                ImGui::SliderFloat("Field of view / zoom (deg)", &S.fov, 25.f, 100.f);
                if (S.projType == 2) {
                    ImGui::SliderFloat("Oblique shear", &S.obliqueShear, 0.f, 1.f);
                    ImGui::SliderFloat("Oblique angle", &S.obliqueAngle, 0.f, 90.f);
                }
                ImGui::TextDisabled("Perspective: depth convergence | Orthographic: parallel | Oblique: parallel + shear");
                if (S.scene == SCENE_NECKER) {
                    if (ImGui::Button("Ambiguous preset")) { S.projType = 1; S.lighting = false; S.shadows = false; }
                    ImGui::SameLine();
                    if (ImGui::Button("Depth-cue preset")) { S.projType = 0; S.lighting = true; S.shadows = true; }
                }
                auto mat = [&](const char* name, const glm::mat4& m) {
                    if (ImGui::TreeNode(name)) {
                        for (int r = 0; r < 4; ++r) ImGui::Text("[% .3f  % .3f  % .3f  % .3f]", m[0][r], m[1][r], m[2][r], m[3][r]);
                        ImGui::TreePop();
                    }
                };
                mat("Model matrix (object rotation)", modelMatrixFor(S, animTime));
                mat("View matrix (camera)", lastView);
                mat("Projection matrix", lastProj);
            }

            if (ImGui::CollapsingHeader("EXPLAIN & MEASURE", ImGuiTreeNodeFlags_DefaultOpen)) {
                CB("Vanishing-point overlay", &S.showVP);
                ImGui::TextDisabled("Red = real edges + their true vanishing points. Green dashed = the apparent shape's.");
                if (ImGui::Checkbox("3D measure tool (left-click 2 points)", &S.measureMode)) { measurePts.clear(); g_audio.play(SFX_CLICK); }
                if (S.measureMode) {
                    if (ImGui::Button("Clear measurement")) measurePts.clear();
                    ImGui::Text("Picked points: %d / 2", (int)measurePts.size());
                    if (measurePts.size() >= 1) ImGui::Text("A: (%.2f, %.2f, %.2f)", measurePts[0].x, measurePts[0].y, measurePts[0].z);
                    if (measurePts.size() >= 2) {
                        ImGui::Text("B: (%.2f, %.2f, %.2f)", measurePts[1].x, measurePts[1].y, measurePts[1].z);
                        ImVec2 a, b; glm::mat4 VPm = lastProj * lastView; float px = 0.f;
                        if (toScreen(VPm, measurePts[0], disp.x, disp.y, a) && toScreen(VPm, measurePts[1], disp.x, disp.y, b))
                            px = std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
                        ImGui::TextColored(cyan, "True 3D distance: %.3f units", glm::length(measurePts[0] - measurePts[1]));
                        ImGui::TextColored(ImVec4(1.f, .82f, .35f, 1.f), "Projected distance: %.1f pixels", px);
                    }
                }
                if (!scene.measures.empty()) {
                    ImGui::Separator();
                    ImGui::Text("Bars (auto-measure)");
                    glm::mat4 VPm = lastProj * lastView;
                    for (auto& mp : scene.measures) {
                        ImVec2 a, b; float px = 0.f;
                        if (toScreen(VPm, mp.a, disp.x, disp.y, a) && toScreen(VPm, mp.b, disp.x, disp.y, b))
                            px = std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
                        ImGui::Text("%s: true %.3f m | apparent %.1f px", mp.label.c_str(), glm::length(mp.a - mp.b), px);
                    }
                }
                if (S.scene == SCENE_PONZO) {
                    CB("Quiz mode", &S.quizMode);
                    if (S.quizMode) {
                        if (quizState == 0) {
                            ImGui::Text("Are the TRUE lengths of the two bars equal?");
                            if (ImGui::Button("Equal")) { quizGuessEqual = true; quizState = 1; g_audio.play(SFX_CLICK); }
                            ImGui::SameLine();
                            if (ImGui::Button("Not equal")) { quizGuessEqual = false; quizState = 1; g_audio.play(SFX_CLICK); }
                        } else {
                            ImGui::TextColored(quizGuessEqual ? green : ImVec4(1.f, .4f, .3f, 1.f),
                                quizGuessEqual ? "Correct - they are equal (see the measurements above)." : "Not quite - they are equal. The rails fooled you.");
                            if (ImGui::Button("Try again")) quizState = 0;
                        }
                    }
                }
            }

            if (ImGui::CollapsingHeader("LIGHTING, SHADOWS & MATERIAL")) {
                CB("Lighting (L; off = flat albedo)", &S.lighting);
                CB("Smooth shading (off = flat)", &S.smoothShading);
                const char* shadingNames[] = { "Standard", "Toon (cartoon)" };
                ImGui::Combo("Shading style", &S.shadingMode, shadingNames, 2);
                const char* lightNames[] = { "Dim", "Standard", "Bright" };
                ImGui::Combo("Light level (O)", &S.lightLevel, lightNames, 3);
                CB("Planar shadows", &S.shadows);
                ImGui::SliderFloat("Shadow intensity", &S.shadowAlpha, .05f, .85f, "%.2f");
                CB("Wireframe (G)", &S.wireframe);
                CB("Floor pattern (H)", &S.floorPattern);
                CB("Procedural surface noise", &S.surfaceTexture);
                ImGui::Separator();
                ImGui::Text("MOVABLE LIGHT SOURCE");
                CB("Show light marker", &S.showLightBulb);
                ImGui::SliderFloat3("Point light position", &S.lightPos.x, -10.f, 10.f);
                ImGui::SliderFloat("Point light intensity", &S.lightIntensity, 0.f, 2.f);
                CB("Directional light", &S.dirLight);
                ImGui::SliderFloat3("Directional light dir", &S.dirLightDir.x, -1.f, 1.f);
                ImGui::SliderFloat("Directional intensity", &S.dirIntensity, 0.f, 1.f);
                ImGui::SliderFloat("Ambient", &S.ambient, 0.f, 1.f);
                if (ImGui::Button("Reset light position")) S.lightPos = glm::vec3(0.f, 6.f, 5.f);
                ImGui::Separator();
                ImGui::Text("LIGHT ANIMATION");
                CB("Animate light around the scene", &S.lightAnim);
                ImGui::SliderFloat("Orbit radius", &S.lightAnimRadius, .5f, 8.f);
                ImGui::SliderFloat("Orbit speed", &S.lightAnimSpeed, .1f, 3.f);
                ImGui::Separator();
                ImGui::Text("MATERIAL EDITOR");
                CB("Apply custom colour to objects", &S.materialEditor);
                ImGui::ColorEdit3("Object colour", S.materialColor);
                ImGui::SliderFloat("Shininess", &S.shininess, 2.f, 128.f, "%.0f");
                ImGui::SliderFloat("Specular strength", &S.specular, 0.f, 1.f, "%.2f");
                ImGui::Separator();
                ImGui::Text("ATMOSPHERIC FOG");
                CB("Enable fog", &S.fogEnabled);
                ImGui::SliderFloat("Fog density", &S.fogDensity, .005f, .12f, "%.3f");
                ImGui::Separator();
                const char* themeNames[] = { "Classic", "Cool", "Vibrant" };
                ImGui::Combo("Colour theme (T)", &S.colorTheme, themeNames, 3);
            }

            if (ImGui::CollapsingHeader("STEREO (red-cyan anaglyph)")) {
                CB("Anaglyph stereo", &S.stereo);
                ImGui::SliderFloat("Eye separation (m)", &S.eyeSep, .02f, .4f);
                ImGui::TextDisabled("Binocular disparity exposes the true depth of the Ames room. Wear red-cyan glasses.");
            }

            if (ImGui::CollapsingHeader("3D TRANSFORM DEMO")) {
                ImGui::SliderFloat("X offset", &S.tfOffX, -2.5f, 2.5f);
                ImGui::SliderFloat("Y offset", &S.tfOffY, -1.5f, 2.5f);
                ImGui::SliderFloat("Z offset", &S.tfOffZ, -2.5f, 2.5f);
                ImGui::SliderFloat("Base object scale", &S.tfScale, .5f, 2.5f);
                ImGui::SliderFloat("Manual rotation angle", &S.tfRot, 0.f, 360.f);
                ImGui::SliderFloat("Manual X rotation", &S.manualRot[0], -180.f, 180.f);
                ImGui::SliderFloat("Manual Y rotation", &S.manualRot[1], -180.f, 180.f);
                ImGui::SliderFloat("Manual Z rotation", &S.manualRot[2], -180.f, 180.f);
                ImGui::SliderFloat("Translation amplitude", &S.tfAmp, .25f, 2.25f);
                CB("Translation animation", &S.tfTranslate);
                CB("Rotate around X / Y / Z", &S.tfRotateAxes);
                CB("Pulsing scale animation", &S.tfPulse);
                if (ImGui::Button("Reset transforms")) {
                    S.tfOffX = S.tfOffY = S.tfOffZ = 0.f; S.tfScale = 1.35f; S.tfRot = 0.f; S.tfAmp = 1.25f;
                    S.manualRot[0] = S.manualRot[1] = S.manualRot[2] = 0.f;
                    S.tfTranslate = S.tfRotateAxes = S.tfPulse = true;
                }
            }

            if (ImGui::CollapsingHeader("SAVE / LOAD & SCREENSHOT GALLERY")) {
                if (ImGui::Button("Save settings")) saveUserSettings();
                ImGui::SameLine();
                if (ImGui::Button("Load settings")) loadUserSettings();
                ImGui::TextDisabled("Settings file: IllusionLab3D_settings.txt");
                if (ImGui::Button("Capture gallery screenshot")) {
                    ++galleryIndex; screenshotRequested = true;
                    shotName = "IllusionLab3D_Gallery_" + std::to_string(galleryIndex) + ".bmp";
                }
                ImGui::Text("Gallery captures requested: %d", galleryIndex);
                ImGui::TextDisabled("Screenshots include the overlays and are saved in the working directory.");
            }

            if (ImGui::CollapsingHeader("SOUND")) {
                CB("Sound effects", &S.sound);
                CB("Ambient loop (miniaudio only)", &S.ambientSound);
                ImGui::SliderFloat("Volume", &S.volume, 0.f, 1.f);
                ImGui::TextDisabled("Backend: %s", g_audio.backend);
                if (!g_audio.ok) ImGui::TextDisabled("No audio device found - running silent.");
            }

            if (ImGui::CollapsingHeader("CAMERA & RESET")) {
                if (ImGui::Button("Reset all settings")) {
                    applyPreset(0); S.projType = 0; S.fov = 55.f; S.wireframe = false; S.floorPattern = true;
                    S.shadows = true; S.smoothShading = true; S.camReveal = 0; S.stereo = false; S.measureMode = false; S.showVP = false;
                    S.materialEditor = false; S.lightAnim = false; S.flyMode = false;
                    S.tfOffX = S.tfOffY = S.tfOffZ = 0.f; S.tfScale = 1.35f; S.tfRot = 0.f; S.tfAmp = 1.25f;
                    snapToSweetSpot();
                }
                ImGui::TextDisabled("Arrow-key look speed: %s (F, F1-F3)", cameraSpeedPreset == 0 ? "Slow" : (cameraSpeedPreset == 1 ? "Normal" : "Fast"));
            }

            if (ImGui::CollapsingHeader("PROJECT INFO & LEARNING GUIDE")) {
                ImGui::TextColored(cyan, "Current scene: %s", kLearnTitle[S.scene]);
                ImGui::TextWrapped("%s", kLearnText[S.scene]);
                ImGui::Separator();
                ImGui::TextColored(cyan, "GRAPHICS CONCEPTS USED");
                ImGui::BulletText("3D modelling: boxes, bars, spheres with real normals.");
                ImGui::BulletText("Transformations: ray sliding, rotation, scaling, shadow matrix.");
                ImGui::BulletText("Projections: perspective, orthographic, oblique.");
                ImGui::BulletText("Lighting: point + directional light, flat / smooth / toon.");
                ImGui::BulletText("Line drawing: DDA vanishing-point overlay.");
                ImGui::BulletText("Interaction: ray picking, sliders, keyboard walk-through.");
                ImGui::BulletText("Sound: chime on alignment, whoosh on reveal, clicks.");
            }

            if (ImGui::CollapsingHeader("KEYBOARD GUIDE")) {
                ImGui::BulletText("W A S D move (Shift = slow) | hold RIGHT mouse = look");
                ImGui::BulletText("Arrow keys look | F / F1-F3 look speed | [ ] or wheel = FOV");
                ImGui::BulletText("1-6 scene | R snap to sweet spot | Space/Ctrl height (fly mode)");
                ImGui::BulletText("I illusion on/off | M animate | L lighting | C ceiling");
                ImGui::BulletText("T theme | O light level | P anim speed | B preset | V reset");
                ImGui::BulletText("Q/E left figure size | Z/X right figure size");
                ImGui::BulletText("G wireframe | H floor pattern | K screenshot (BMP)");
            }
        }
        ImGui::End();

        // ================================================================ effective camera (camera reveal)
        FPCamera eff = cam;
        if (S.camReveal > 1e-4f) {
            float e = smooth01(S.camReveal);
            glm::vec3 d0 = cam.front(), d1 = glm::normalize(M.revTarget - M.revPos);
            eff.pos = glm::mix(cam.pos, M.revPos, e);
            eff.setDir(glm::normalize(glm::mix(d0, d1, e)));      // normalised linear interpolation of direction
        }

        // ================================================================ scene build
        AppState buildS = S;
        if (S.scene == SCENE_AMES && eff.pos.y > 3.3f) buildS.showCeiling = false;   // never hide the view from above
        buildScene(scene, buildS, animTime, aligned);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(scene.v.size() * sizeof(Vertex)), scene.v.data(), GL_STREAM_DRAW);

        float focusDist = glm::length(M.target - eff.pos);
        glm::mat4 proj = buildProjection(aspect, focusDist);
        glm::mat4 view = eff.view();
        lastView = view; lastProj = proj;

        // ---- measure tool: ray from the mouse through the scene (works for any projection)
        if (pickRequested) {
            pickRequested = false;
            float nx = (float)(2.0 * pickX / disp.x - 1.0), ny = (float)(1.0 - 2.0 * pickY / disp.y);
            glm::mat4 inv = glm::inverse(proj * view);
            glm::vec4 n0 = inv * glm::vec4(nx, ny, -1.f, 1.f), f0 = inv * glm::vec4(nx, ny, 1.f, 1.f);
            glm::vec3 ro = glm::vec3(n0) / n0.w, rd = glm::normalize(glm::vec3(f0) / f0.w - ro);
            float t;
            if (pickScene(scene, ro, rd, t)) {
                if (measurePts.size() >= 2) measurePts.clear();
                measurePts.push_back(ro + rd * t);
                g_audio.play(SFX_CLICK);
            }
        }

        // ================================================================ render
        glViewport(0, 0, fbw, fbh);
        glClearColor(clearCol.r, clearCol.g, clearCol.b, 1.f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glUseProgram(prog);
        glBindVertexArray(vao);

        const float levelMul[3] = { .55f, 1.f, 1.45f };
        auto drawPass = [&](const glm::mat4& V, const glm::mat4& P, glm::vec3 camPos) {
            glUniformMatrix4fv(uView, 1, GL_FALSE, glm::value_ptr(V));
            glUniformMatrix4fv(uProj, 1, GL_FALSE, glm::value_ptr(P));
            glUniform1i(uShadowPass, 0);
            glUniform1i(uSmooth, S.smoothShading ? 1 : 0);
            glUniform1i(uLighting, S.lighting ? 1 : 0);
            glUniform1i(uToon, S.shadingMode == 1 ? 1 : 0);
            glUniform1i(uTexture, S.surfaceTexture ? 1 : 0);
            glUniform1i(uFog, S.fogEnabled ? 1 : 0);
            glUniform1f(uFogDensity, S.fogDensity);
            glUniform3f(uFogColor, clearCol.r, clearCol.g, clearCol.b);
            glUniform1i(uUseMat, 0);
            glUniform3f(uMatColor, S.materialColor[0], S.materialColor[1], S.materialColor[2]);
            glUniform1f(uAmbient, S.ambient); glUniform1f(uSpec, S.specular); glUniform1f(uShin, S.shininess);
            glUniform1f(uLightI, S.lightIntensity * levelMul[glm::clamp(S.lightLevel, 0, 2)]);
            glUniform1f(uDirI, S.dirLight ? S.dirIntensity : 0.f);
            glUniform3fv(uCamPos, 1, glm::value_ptr(camPos));
            glUniform3fv(uLightPos, 1, glm::value_ptr(S.lightPos));
            glUniform3fv(uDirDir, 1, glm::value_ptr(S.dirLightDir));
            glUniform1f(uShadowAlpha, S.shadowAlpha);
            glPolygonMode(GL_FRONT_AND_BACK, S.wireframe ? GL_LINE : GL_FILL);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)scene.v.size());

            if (S.materialEditor && !scene.casters.empty()) {         // custom material on the objects (people, bars, props)
                glUniform1i(uUseMat, 1);
                glDepthFunc(GL_LEQUAL);
                for (auto& r : scene.casters) glDrawArrays(GL_TRIANGLES, r.first, r.second - r.first);
                glDepthFunc(GL_LESS);
                glUniform1i(uUseMat, 0);
            }
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

            if (S.shadows && !scene.casters.empty()) {                // planar projected shadows from the point light
                glm::mat4 SM = planarShadowMatrix(scene.shadowPlane, glm::vec4(S.lightPos, 1.f));
                glUniformMatrix4fv(uShadow, 1, GL_FALSE, glm::value_ptr(SM));
                glUniform1i(uShadowPass, 1);
                glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glEnable(GL_STENCIL_TEST); glStencilFunc(GL_EQUAL, 0, 0xFF); glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);  // no double-darkening
                glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-2.f, -2.f);
                glDepthMask(GL_FALSE);
                for (auto& r : scene.casters) glDrawArrays(GL_TRIANGLES, r.first, r.second - r.first);
                glDepthMask(GL_TRUE);
                glDisable(GL_POLYGON_OFFSET_FILL); glDisable(GL_STENCIL_TEST); glDisable(GL_BLEND);
                glUniform1i(uShadowPass, 0);
            }
        };

        if (S.stereo) {
            glm::vec3 r = eff.right(), f = eff.front();
            for (int eye = 0; eye < 2; ++eye) {
                glm::vec3 p = eff.pos + r * ((eye == 0 ? -.5f : .5f) * S.eyeSep);
                glm::mat4 V = glm::lookAt(p, p + f, glm::vec3(0, 1, 0));
                if (eye == 0) glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_TRUE);            // left eye -> red
                else { glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE); glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT); }  // right eye -> cyan
                drawPass(V, proj, p);
            }
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        } else drawPass(view, proj, eff.pos);

        // ================================================================ 2D overlays
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        glm::mat4 VPm = proj * view;
        if (S.peephole && S.scene != SCENE_TRANSFORM) drawPeephole(dl, disp.x, disp.y);
        if (S.showVP) {
            int inf = 0;
            drawVanishingOverlay(dl, scene, VPm, disp.x, disp.y, inf);
            if (inf > 0) dl->AddText(ImVec2(disp.x * .5f - 200.f, 12.f), IM_COL32(255, 220, 120, 255), "Some vanishing points are at infinity (parallel lines / parallel projection)");
        }
        if (S.scene != SCENE_TRANSFORM) {          // alignment crosshair + badge
            ImU32 c = aligned ? IM_COL32(60, 255, 120, 255) : IM_COL32(255, 200, 60, 200);
            dl->AddCircle(ImVec2(disp.x * .5f, disp.y * .5f), 14.f, c, 24, 2.f);
            dl->AddLine(ImVec2(disp.x * .5f - 6, disp.y * .5f), ImVec2(disp.x * .5f + 6, disp.y * .5f), c, 2.f);
            dl->AddLine(ImVec2(disp.x * .5f, disp.y * .5f - 6), ImVec2(disp.x * .5f, disp.y * .5f + 6), c, 2.f);
            if (aligned) dl->AddText(ImVec2(disp.x * .5f - 60.f, disp.y - 42.f), IM_COL32(60, 255, 120, 255), "ALIGNED - sweet spot");
        }
        dl->AddText(ImVec2(disp.x - 330.f, 10.f), IM_COL32(220, 230, 255, 255), M.name);
        if (S.measureMode)
            for (size_t i = 0; i < measurePts.size(); ++i) {
                ImVec2 a;
                if (toScreen(VPm, measurePts[i], disp.x, disp.y, a)) {
                    dl->AddCircleFilled(a, 6.f, i == 0 ? IM_COL32(70, 235, 130, 255) : IM_COL32(255, 95, 85, 255));
                    dl->AddText(ImVec2(a.x + 10, a.y - 16), IM_COL32(255, 255, 255, 255), i == 0 ? "A" : "B");
                    if (i == 1) {
                        ImVec2 b;
                        if (toScreen(VPm, measurePts[0], disp.x, disp.y, b)) {
                            ddaLine(dl, a.x, a.y, b.x, b.y, IM_COL32(255, 210, 55, 255), disp.x, disp.y);
                            char label[96];
                            std::snprintf(label, sizeof(label), "3D: %.3f units", glm::length(measurePts[0] - measurePts[1]));
                            dl->AddText(ImVec2((a.x + b.x) * .5f + 8, (a.y + b.y) * .5f - 18), IM_COL32(255, 230, 120, 255), label);
                        }
                    }
                }
            }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        if (screenshotRequested) {
            screenshotRequested = false;
            saveBMP(fbw, fbh, shotName.empty() ? "IllusionLab3D_shot_" + std::to_string(++screenshotCount) + ".bmp" : shotName);
            shotName.clear();
        }
        titleTimer += dt;                                          // short title, refreshed once a second
        if (titleTimer > 1.f) {
            titleTimer = 0.f;
            std::string t = std::string("IllusionLab 3D | ") + M.name + " | " + std::to_string((int)fpsShown) + " FPS";
            glfwSetWindowTitle(window, t.c_str());
        }
        glfwSwapBuffers(window);
    }

    g_audio.shutdown();
    glDeleteVertexArrays(1, &vao); glDeleteBuffers(1, &vbo); glDeleteProgram(prog);
    ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
    glfwTerminate();
    return 0;
}