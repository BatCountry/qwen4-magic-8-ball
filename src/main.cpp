#ifdef __EMSCRIPTEN__
#include "webcontext.h" // WebGPU backend; presents the same surface as VkContext
using VkContext = GfxContext;
#else
#include "vkcontext.h"
#endif
#include "geom.h"
#include "physics.h"
#include "scene.h"
#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static const std::vector<std::string> kAnswers = {
    "It is certain",
    "It is decidedly so",
    "Without a doubt",
    "Yes definitely",
    "You may rely on it",
    "As I see it, yes",
    "Most likely",
    "Outlook good",
    "Yes",
    "Signs point to yes",
    "Reply hazy, try again",
    "Ask again later",
    "Better not tell you now",
    "Cannot predict now",
    "Concentrate and ask again",
    "Do not count on it",
    "My reply is no",
    "My sources say no",
    "Outlook not so good",
    "Very doubtful",
};

namespace {

Vec3 vadd(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 vsub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vmul(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float vdot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vcross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 vnorm(const Vec3& a) {
    float l = sqrtf(vdot(a, a));
    return l > 1e-8f ? vmul(a, 1.0f / l) : Vec3{0, 0, 0};
}

void mat4Persp(float* m, float fovy, float aspect, float zn, float zf) {
    float f = 1.0f / tanf(fovy * 0.5f);
    memset(m, 0, 64);
    m[0] = f / aspect;
    m[5] = f;
    m[10] = (zf + zn) / (zn - zf);
    m[11] = -1.0f;
    m[14] = (2.0f * zf * zn) / (zn - zf);
}

void mat4LookAt(float* m, const Vec3& e, const Vec3& c, const Vec3& up) {
    Vec3 z = vnorm(vsub(e, c));
    Vec3 x = vnorm(vcross(up, z));
    Vec3 y = vcross(z, x);
    m[0] = x.x; m[1] = y.x; m[2] = z.x; m[3] = 0;
    m[4] = x.y; m[5] = y.y; m[6] = z.y; m[7] = 0;
    m[8] = x.z; m[9] = y.z; m[10] = z.z; m[11] = 0;
    m[12] = -vdot(x, e); m[13] = -vdot(y, e); m[14] = -vdot(z, e); m[15] = 1;
}

void mat4Mul(float* out, const float* a, const float* b) { // out = a * b
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] +
                           a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    memcpy(out, t, 64);
}

void quatToMat4(const Quat& q, const Vec3& p, float* m) {
    float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y + w * z); m[2] = 2 * (x * z - w * y); m[3] = 0;
    m[4] = 2 * (x * y - w * z); m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z + w * x); m[7] = 0;
    m[8] = 2 * (x * z + w * y); m[9] = 2 * (y * z - w * x); m[10] = 1 - 2 * (x * x + y * y); m[11] = 0;
    m[12] = p.x; m[13] = p.y; m[14] = p.z; m[15] = 1;
}

std::string exeDir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    buf[n] = 0;
    std::string s(buf);
    size_t p = s.find_last_of('/');
    return p == std::string::npos ? std::string(".") : s.substr(0, p);
}

} // namespace

int main(int argc, char** argv) {
    std::string shotPath, autoDir;
#ifdef __EMSCRIPTEN__
    // Preloaded into MEMFS by the web build (see docs/wasm-port.md).
    std::string fontPath = "assets/DejaVuSans-Bold.ttf";
#else
    std::string fontPath = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf";
#endif
    bool headless = false;
    float camYaw = 0.0f, camPitch = 0.62f, camDist = 3.6f;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shotPath = argv[++i];
        else if (!strcmp(argv[i], "--auto") && i + 1 < argc) autoDir = argv[++i];
        else if (!strcmp(argv[i], "--font") && i + 1 < argc) fontPath = argv[++i];
        else if (!strcmp(argv[i], "--headless")) headless = true;
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) camYaw = strtof(argv[++i], nullptr);
        else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) camPitch = strtof(argv[++i], nullptr);
        else if (!strcmp(argv[i], "--dist") && i + 1 < argc) camDist = strtof(argv[++i], nullptr);
    }

    if (!autoDir.empty()) mkdir(autoDir.c_str(), 0755);

    SDL_Init(SDL_INIT_VIDEO);
#ifdef __EMSCRIPTEN__
    // Canvas-based SDL port: there is no Vulkan surface to request.
    const Uint32 winFlags = headless ? SDL_WINDOW_HIDDEN : 0;
#else
    const Uint32 winFlags = SDL_WINDOW_VULKAN | (headless ? SDL_WINDOW_HIDDEN : 0);
#endif
    SDL_Window* win = SDL_CreateWindow("Magic 8 Ball", 1280, 800, winFlags);
    if (!win) {
        fprintf(stderr, "SDL window: %s\n", SDL_GetError());
        return 1;
    }

    VkContext ctx;
    if (!ctx.init(win, "Magic 8 Ball")) return 1;

    std::string sd = exeDir() + "/shaders/";
#ifdef __EMSCRIPTEN__
    static constexpr const char* kShaderExt = ".wgsl";
#else
    static constexpr const char* kShaderExt = ".spv";
#endif
    auto S = [&](const char* base) { return sd + base + kShaderExt; };
    GfxPipeline plOpaque, plDie, plFluid, plGlass, plDecal, plInner;
    CullMode oc = getenv("M8B_NOCULL") ? CullMode::None : CullMode::Back;
    if (!ctx.makePipeline(S("common.vert").c_str(), S("opaque.frag").c_str(),
                          true, false, oc, &plOpaque) ||
        !ctx.makePipeline(S("common.vert").c_str(), S("inner.frag").c_str(),
                          true, false, CullMode::Front, &plInner) ||
        !ctx.makePipeline(S("common.vert").c_str(), S("die.frag").c_str(),
                          true, false, CullMode::Back, &plDie) ||
        !ctx.makePipeline(S("common.vert").c_str(), S("fluid.frag").c_str(),
                          false, true, CullMode::None, &plFluid) ||
        !ctx.makePipeline(S("common.vert").c_str(), S("glass.frag").c_str(),
                          false, true, CullMode::None, &plGlass) ||
        !ctx.makePipeline(S("common.vert").c_str(), S("decal.frag").c_str(),
                          false, true, oc, &plDecal))
        return 1;

    // Geometry + die inscription atlas.
    DieBuild die = buildDie(kAnswers, fontPath);
    if (die.mesh.verts.empty()) return 1;
    MeshGPU mShell, mCaps, mFluidV, mGlass, mDie, mText, mDecal;
    if (!ctx.uploadMesh(buildShell(), mShell) ||
        !ctx.uploadMesh(buildCapsuleSolid(), mCaps) ||
        !ctx.uploadMesh(buildFluidVolume(), mFluidV) ||
        !ctx.uploadMesh(buildGlass(), mGlass) ||
        !ctx.uploadMesh(die.mesh, mDie) ||
        !ctx.uploadMesh(die.text, mText) ||
        !ctx.uploadMesh(die.decal, mDecal))
        return 1;
    printf("[m8b] meshes: shell=%u/%u caps=%u/%u fluidV=%u/%u glass=%u/%u die=%u/%u\n",
           mShell.vCount, mShell.iCount, mCaps.vCount, mCaps.iCount,
           mFluidV.vCount, mFluidV.iCount,
           mGlass.vCount, mGlass.iCount, mDie.vCount, mDie.iCount);
    fflush(stdout);
    GfxImage atlasImg; GfxImageView atlasView;
    if (!ctx.uploadAtlas(die.aw, die.ah, die.amips, die.atlas, &atlasImg, &atlasView)) return 1;
    ctx.setAtlas(atlasView);

    printf("[m8b] controls: drag=orbit  wheel=zoom  SPACE=shake  R=reset  ESC=quit\n");
    fflush(stdout);

    DieBody body;
    const Icosahedron& ico = die.ico;
    if (const char* mf = getenv("M8B_FACE")) {
        // Debug: pin a specific face against the window in its docked pose.
        body.forceDock(atoi(mf), die.ico);
    } else {   // Random starting orientation plus a shake: every launch tumbles to a
        // different answer instead of restarting from the same docked pose.
        std::uniform_real_distribution<float> d01(0.0f, 1.0f);
        float ct = 1.0f - 2.0f * d01(body.rng);
        float ph = (float)(2.0 * M_PI * d01(body.rng));
        float st = sqrtf(fmaxf(0.0f, 1.0f - ct * ct));
        Vec3 axis{st * cosf(ph), st * sinf(ph), ct};
        float ha = (float)(M_PI * d01(body.rng)); // half-angle, uniform in [0, pi)
        body.q = Quat{axis.x * sinf(ha), axis.y * sinf(ha),
                      axis.z * sinf(ha), cosf(ha)};
        body.shake();
    }

    // Camera
    float yaw = camYaw, pitch = camPitch, dist = camDist;
    // M8B_TGTY shifts the orbit target in Y so face-inspection captures can
    // center the docked die (which sits at y ~ 0.63..0.93) in frame.
    float tgtY = -0.02f;
    if (const char* ty = getenv("M8B_TGTY")) tgtY = strtof(ty, nullptr);
    const Vec3 target{0, tgtY, 0};
    const Vec3 lightDir = vnorm({0.45f, 0.8f, 0.5f});

    bool dragging = false;
    float lastX = 0, lastY = 0;
    bool running = true, exitAfterFrame = false;
    int lastSettled = -1;

    // Auto script state
    int autoStage = 0;
    float autoT = 0;

    float physAccum = 0;
    const float kH = 1.0f / 240.0f;
    float timeSec = 0;
    Uint64 prev = SDL_GetPerformanceCounter();
    const float invFreq = 1.0f / (float)SDL_GetPerformanceFrequency();

    while (running) {
#ifdef __EMSCRIPTEN__
        gfxWebYield(); // rAF pacing: lets input dispatch + frame compositing run
#endif
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_EVENT_QUIT: running = false; break;
                case SDL_EVENT_KEY_DOWN:
                    if (ev.key.scancode == SDL_SCANCODE_ESCAPE) running = false;
                    else if (ev.key.scancode == SDL_SCANCODE_SPACE) body.shake();
                    else if (ev.key.scancode == SDL_SCANCODE_R) body.reset();
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        dragging = true;
                        lastX = ev.button.x;
                        lastY = ev.button.y;
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP: dragging = false; break;
                case SDL_EVENT_MOUSE_MOTION:
                    if (dragging) {
                        yaw -= (ev.motion.x - lastX) * 0.005f;
                        pitch += (ev.motion.y - lastY) * 0.005f;
                        pitch = std::clamp(pitch, -1.45f, 1.50f);
                        lastX = ev.motion.x;
                        lastY = ev.motion.y;
                    }
                    break;
                case SDL_EVENT_MOUSE_WHEEL:
                    dist *= expf(-ev.wheel.y * 0.08f);
                    dist = std::clamp(dist, 1.8f, 9.0f);
                    break;
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    ctx.setDirty(true);
                    break;
                default: break;
            }
        }

        Uint64 now = SDL_GetPerformanceCounter();
        float dt = std::min((float)(now - prev) * invFreq, 1.0f / 30.0f);
        prev = now;
        timeSec += dt;

        // Physics (fixed step).
        body.wave *= expf(-1.1f * dt);
        physAccum += dt;
        int steps = 0;
        while (physAccum >= kH && steps < 12) {
            body.step(kH, ico);
            physAccum -= kH;
            steps++;
        }
        if (steps == 12) physAccum = 0;

        if (body.settledFace != lastSettled) {
            if (body.settledFace >= 0)
                printf("[m8b] answer: %s\n", kAnswers[body.settledFace].c_str()), fflush(stdout);
            lastSettled = body.settledFace;
        }
        // Scripted capture runs.
        if (!autoDir.empty() || !shotPath.empty()) {
            autoT += dt;
            if (autoDir.empty()) {
                // --shot: wait for the die to settle, capture once, exit.
                bool imm = getenv("M8B_IMMEDIATE") != nullptr;
                if (autoStage == 0 && (imm || (body.settledFace >= 0 && autoT > 0.8f))) {
                    ctx.requestCapture(shotPath);
                    autoStage = 1;
                } else if (autoStage == 1) {
                    exitAfterFrame = true;
                }
            } else {
                // --auto: shake -> tumble capture -> settle -> answer capture.
                if (autoStage == 0) {
                    if (autoT > 1.6f) { body.shake(); autoStage = 1; }
                } else if (autoStage == 1) {
                    if (autoT > 3.2f) {
                        ctx.requestCapture(autoDir + "/02_tumble.png");
                        autoStage = 2;
                    }
                } else if (autoStage == 2) {
                    if (body.settledFace >= 0 && autoT > 4.5f) {
                        printf("[dbg] settled face=%d p=(%.3f,%.3f,%.3f) v=(%.3f,%.3f,%.3f)\n",
                               body.settledFace, body.p.x, body.p.y, body.p.z, body.v.x, body.v.y, body.v.z);
                        fflush(stdout);
                        ctx.requestCapture(autoDir + "/03_answer.png");
                        autoStage = 3;
                    }
                } else if (autoStage == 3) {
                    exitAfterFrame = true;
                }
            }
        }

        // Camera + frame data.
        Vec3 eye = vadd(target, {dist * sinf(yaw) * cosf(pitch),
                                 dist * sinf(pitch),
                                 dist * cosf(yaw) * cosf(pitch)});
        float view[16], proj[16], viewProj[16];
        mat4LookAt(view, eye, target, {0, 1, 0});
        int winW, winH;
        SDL_GetWindowSizeInPixels(win, &winW, &winH);
        mat4Persp(proj, 45.0f * (float)M_PI / 180.0f,
                  (float)std::max(1, winW) / (float)std::max(1, winH), 0.05f, 50.0f);
        mat4Mul(viewProj, proj, view);

        FrameData fd{};
        memcpy(fd.viewProj, viewProj, 64);
        fd.camPos[0] = eye.x; fd.camPos[1] = eye.y; fd.camPos[2] = eye.z; fd.camPos[3] = 0;
        fd.lightDir[0] = lightDir.x; fd.lightDir[1] = lightDir.y; fd.lightDir[2] = lightDir.z; fd.lightDir[3] = 0;
        fd.p0[0] = timeSec;
        fd.p0[1] = body.wave;
        fd.p0[2] = m8b::kWindowY;
        fd.p1[0] = m8b::kFluidY;

        if (!ctx.beginFrame(fd)) continue;

        static const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        float dieModel[16];
        quatToMat4(body.q, body.p, dieModel);

        auto pc = [](const float* model, const float* tint, const float* params) {
            PushConstants c;
            memcpy(c.model, model, 64);
            memcpy(c.tint, tint, 16);
            memcpy(c.params, params, 16);
            return c;
        };
        static const float kWhite[4] = {1, 1, 1, 1};
        static const float kZero[4] = {0, 0, 0, 0};

        // Opaque
        const char* only = getenv("M8B_ONLY");
        auto want = [&](const char* n) { return !only || strstr(only, n); };
        if (want("shell"))
        ctx.draw(mShell, plOpaque, pc(ident, (const float[]){0.022f, 0.024f, 0.032f, 1},
                                     (const float[]){0.55f, 90, 0, 0}));
        // Inner surface of the shell, front-face culled: an inky backdrop so
        // rays entering through the window never reach the clear color.
        if (want("inner"))
        ctx.draw(mShell, plInner, pc(ident, (const float[]){0.004f, 0.005f, 0.010f, 1},
                                     (const float[]){0, 0, 0, 0}));
        if (want("caps"))
        ctx.draw(mCaps, plOpaque, pc(ident, (const float[]){0.025f, 0.027f, 0.036f, 1},
                                     (const float[]){0.35f, 50, 0, 0}));
        // Lettering is shaded through the exact same path as the die body:
        // same pipeline, same tint, same params. Any color difference between
        // them can only come from geometry (depth), never from a flag here.
        if (want("die"))
        ctx.draw(mDie, plDie, pc(dieModel, kWhite, (const float[]){0, 0.20f, 0, 0}));
        if (want("text"))
        ctx.draw(mText, plDie, pc(dieModel, kWhite, (const float[]){0, 0.20f, 0, 0}));
        if (want("decal"))
        ctx.draw(mDecal, plDecal, pc(ident, kWhite, (const float[]){1, 0, 0, 0}));

        // Transparent, back-to-front: dye volume, then glass.
        if (want("fluid"))
        ctx.draw(mFluidV, plFluid, pc(ident, kWhite, kZero));
        if (want("glass"))
        ctx.draw(mGlass, plGlass, pc(ident, (const float[]){0.55f, 0.75f, 1.0f, 1},
                                     (const float[]){0.045f, 0, 0, 0}));
        ctx.endFrame();
        if (exitAfterFrame) break;
    }

    ctx.shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}