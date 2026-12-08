#include <NifFile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace
{
    using namespace nifly;

    constexpr float kHalfWidth = 2.48F;
    constexpr float kHalfLength = 5.12F;
    constexpr float kGripOffset = 3.70F;
    constexpr float kHalfThick = 0.30F;
    constexpr float kBackCapZ = -kHalfThick;
    constexpr float kScreenZ = 0.305F;

    constexpr int kPointsPerCorner = 10;
    constexpr int kOutlineSteps = 4 * kPointsPerCorner;

    const std::string kTextureRoot = "textures\\ScalerPhone\\";
    const std::string kPbrTextureRoot = "textures\\pbr\\ScalerPhone\\";
    constexpr auto kWeaponNode = "WeaponDagger";
    constexpr uint16_t kInventoryRotationX = 1431;
    constexpr uint16_t kInventoryRotationY = 220;
    constexpr uint16_t kInventoryRotationZ1P = 3142;
    constexpr uint16_t kInventoryRotationZ3P = 0;  // Compensates for the 180-degree FitThirdPersonGrip rotation.
    constexpr float kInventoryZoom = 1.15F;

    constexpr uint32_t kPbrFlags1 = SLSF1_SPECULAR | SLSF1_RECEIVE_SHADOWS | SLSF1_CAST_SHADOWS
        | SLSF1_OWN_EMIT | SLSF1_REMAPPABLE_TEXTURES | SLSF1_ZBUFFER_TEST;
    // Community Shaders 1.6 uses the otherwise unused bit to enable TruePBR.
    constexpr uint32_t kPbrFlags2 = SLSF2_ZBUFFER_WRITE | SLSF2_ENVMAP_LIGHT_FADE | SLSF2_UNUSED01;
    static_assert(kPbrFlags1 == 0x82400301 && kPbrFlags2 == 0x00808001);

    struct Mesh
    {
        std::vector<Vector3> vertices;
        std::vector<Vector2> uv;
        std::vector<Triangle> triangles;
    };

    struct ShapeSpec
    {
        std::string name;
        std::string diffuse;
        std::string normal;
        float specularStrength;
        float glossiness;
        Vector3 specularColor;
        bool ownEmit;
        Color4 emissiveColor;
        float emissiveMultiple;
        Mesh mesh;
    };

    // Map local backplate (x, y_local) into left half of Case.dds atlas: u in [0.02, 0.48], v in [0.02, 0.98].
    // Viewing the backplate (+Y up, -Z toward viewer): left is +X, right is -X.
    Vector2 BackUV(float x, float yLocal)
    {
        const float uNorm = 0.5F - x / (2.0F * kHalfWidth);
        const float vNorm = 0.5F - yLocal / (2.0F * kHalfLength);
        return {
            0.02F + std::clamp(uNorm, 0.0F, 1.0F) * 0.46F,
            0.02F + std::clamp(vNorm, 0.0F, 1.0F) * 0.96F
        };
    }

    // Map local front bezel (x, y_local) into front-bezel UV block: u in [0.52, 0.74], v in [0.02, 0.48].
    Vector2 FrontBezelUV(float x, float yLocal)
    {
        const float uNorm = 0.5F + x / (2.0F * kHalfWidth);
        const float vNorm = 0.5F - yLocal / (2.0F * kHalfLength);
        return {
            0.52F + std::clamp(uNorm, 0.0F, 1.0F) * 0.22F,
            0.02F + std::clamp(vNorm, 0.0F, 1.0F) * 0.46F
        };
    }

    // Rounded rectangle outline running CCW when viewed from +Z:
    // corner 0: (+X, +Y), corner 1: (-X, +Y), corner 2: (-X, -Y), corner 3: (+X, -Y).
    std::vector<Vector2> RoundedRectOutline(float halfW, float halfL, float radius, int ptsPerCorner)
    {
        const float r = std::min({ radius, halfW - 0.001F, halfL - 0.001F });
        std::vector<Vector2> pts;
        pts.reserve(static_cast<size_t>(4 * ptsPerCorner));
        const std::array<Vector2, 4> centers{
            Vector2{ halfW - r, halfL - r },
            Vector2{ r - halfW, halfL - r },
            Vector2{ r - halfW, r - halfL },
            Vector2{ halfW - r, r - halfL },
        };
        for (int corner = 0; corner < 4; ++corner) {
            for (int pt = 0; pt < ptsPerCorner; ++pt) {
                const float angle = (corner + static_cast<float>(pt) / (ptsPerCorner - 1)) * std::numbers::pi_v<float> * 0.5F;
                const auto& c = centers[corner];
                pts.push_back({ c.u + std::cos(angle) * r, c.v + std::sin(angle) * r });
            }
        }
        return pts;
    }

    void AppendStrip(Mesh& mesh, uint16_t lowerStart, uint16_t upperStart, uint16_t count, bool flipWinding = false)
    {
        for (uint16_t i = 0; i < count; ++i) {
            const uint16_t next = static_cast<uint16_t>((i + 1) % count);
            const uint16_t l0 = static_cast<uint16_t>(lowerStart + i);
            const uint16_t l1 = static_cast<uint16_t>(lowerStart + next);
            const uint16_t u0 = static_cast<uint16_t>(upperStart + i);
            const uint16_t u1 = static_cast<uint16_t>(upperStart + next);
            if (!flipWinding) {
                mesh.triangles.emplace_back(l0, l1, u1);
                mesh.triangles.emplace_back(l0, u1, u0);
            } else {
                mesh.triangles.emplace_back(l0, u1, l1);
                mesh.triangles.emplace_back(l0, u0, u1);
            }
        }
    }

    void AppendCap(Mesh& mesh, uint16_t start, uint16_t count, Vector3 point, Vector2 uv, bool flipWinding)
    {
        const auto center = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.push_back(point);
        mesh.uv.push_back(uv);
        for (uint16_t i = 0; i < count; ++i) {
            const auto a = static_cast<uint16_t>(start + i);
            const auto b = static_cast<uint16_t>(start + (i + 1) % count);
            mesh.triangles.emplace_back(center, flipWinding ? b : a, flipWinding ? a : b);
        }
    }

    // Add a rounded pill-shaped physical side button protruding along +X.
    void AddSideButton(Mesh& mesh, float yCenterLocal, float halfLenY, float halfThickZ, float baseX, float heightX)
    {
        constexpr int kBtnCornerPts = 4;
        constexpr int kBtnRing = 4 * kBtnCornerPts;
        const float rOuter = std::min(halfThickZ * 0.92F, halfLenY * 0.45F);
        const float rTop = rOuter * 0.72F;

        const auto baseOutline = RoundedRectOutline(halfLenY, halfThickZ, rOuter, kBtnCornerPts);
        const auto midOutline = RoundedRectOutline(halfLenY - 0.012F, halfThickZ - 0.012F, rOuter * 0.85F, kBtnCornerPts);
        const auto topOutline = RoundedRectOutline(halfLenY - 0.032F, halfThickZ - 0.028F, rTop, kBtnCornerPts);

        // Side button UV region: u in [0.77, 0.97], v in [0.21, 0.33].
        auto btnUV = [&](float dy, float dz, float level) -> Vector2 {
            const float u = 0.77F + std::clamp(0.5F + dy / (2.0F * halfLenY), 0.0F, 1.0F) * 0.20F;
            const float v = 0.21F + std::clamp(0.5F + (dz / (2.0F * halfThickZ)) * 0.6F + (level - 0.5F) * 0.2F, 0.0F, 1.0F) * 0.12F;
            return { u, v };
        };

        // Note orientation: button protrudes toward +X.
        // Looking from +X toward -X: right is +Y, up is +Z => (y, z) CCW gives +X normal.
        auto addBtnRing = [&](const std::vector<Vector2>& outline, float xPos, float level) -> uint16_t {
            const auto start = static_cast<uint16_t>(mesh.vertices.size());
            for (const auto& p : outline) {
                mesh.vertices.emplace_back(xPos, yCenterLocal + p.u + kGripOffset, p.v);
                mesh.uv.push_back(btnUV(p.u, p.v, level));
            }
            return start;
        };

        const uint16_t r0 = addBtnRing(baseOutline, baseX - 0.015F, 0.0F);
        const uint16_t r1 = addBtnRing(midOutline, baseX + heightX * 0.65F, 0.6F);
        const uint16_t r2 = addBtnRing(topOutline, baseX + heightX, 1.0F);

        // Verify outward winding for +X protrusion:
        // On ring r0->r1, outline goes CCW in (Y, Z): e1 = (0, dY, dZ) tangent, e2 = (+dX, 0, 0).
        // e1 x e2 = (0, dY, dZ) x (dX, 0, 0) = (0, dZ*dX, -dY*dX).
        // At top (+Z, dY < 0, dZ = 0): e1 x e2 = (0, 0, +|dY|*dX) -> points +Z (outward)!
        // So standard AppendStrip(r0, r1, ...) points outward!
        AppendStrip(mesh, r0, r1, kBtnRing, false);
        AppendStrip(mesh, r1, r2, kBtnRing, false);

        // Top cap at x = baseX + heightX facing +X:
        // (center, r2[i], r2[next]): e1 = (0, y0, z0), e2 = (0, y1, z1) -> e1 x e2 = (y0*z1 - z0*y1, 0, 0) > 0 (+X)!
        const auto capCenter = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.emplace_back(baseX + heightX + 0.004F, yCenterLocal + kGripOffset, 0.0F);
        mesh.uv.push_back(btnUV(0.0F, 0.0F, 1.0F));
        for (uint16_t i = 0; i < kBtnRing; ++i) {
            const uint16_t next = static_cast<uint16_t>((i + 1) % kBtnRing);
            mesh.triangles.emplace_back(capCenter, static_cast<uint16_t>(r2 + i), static_cast<uint16_t>(r2 + next));
        }
        // Close the hidden base inside the frame for the closed-shell geometry check.
        const auto base = addBtnRing(baseOutline, baseX - 0.015F, 0.0F);
        AppendCap(mesh, base, kBtnRing, { baseX - 0.015F, yCenterLocal + kGripOffset, 0.0F },
            btnUV(0.0F, 0.0F, 0.0F), true);
    }

    Mesh BuildCaseMesh()
    {
        Mesh mesh;

        // 1) Backplate curved transition (rings 0 -> 1 -> 2), mapped to BackUV.
        struct RingDef { float inset; float radius; float z; };
        const std::array<RingDef, 3> backRings{ {
            { 0.24F, 0.40F, kBackCapZ },
            { 0.12F, 0.49F, -0.286F },
            { 0.04F, 0.55F, -0.242F },
        } };

        std::array<uint16_t, 3> backStarts{};
        for (size_t r = 0; r < backRings.size(); ++r) {
            backStarts[r] = static_cast<uint16_t>(mesh.vertices.size());
            const auto pts = RoundedRectOutline(
                kHalfWidth - backRings[r].inset,
                kHalfLength - backRings[r].inset,
                backRings[r].radius,
                kPointsPerCorner);
            for (const auto& p : pts) {
                mesh.vertices.emplace_back(p.u, p.v + kGripOffset, backRings[r].z);
                mesh.uv.push_back(BackUV(p.u, p.v));
            }
        }
        AppendStrip(mesh, backStarts[0], backStarts[1], kOutlineSteps, false);
        AppendStrip(mesh, backStarts[1], backStarts[2], kOutlineSteps, false);

        // Close the uninterrupted rear cap at the original glass surface.
        AppendCap(mesh, backStarts[0], kOutlineSteps, { 0.0F, kGripOffset, kBackCapZ }, BackUV(0.0F, 0.0F), true);

        // 2) Metallic mid-frame (rings 2 -> 3 -> 4 -> 5), split vertices for clean side UV + bottom USB-C/speaker UV.
        const std::array<RingDef, 4> frameRings{ {
            { 0.04F, 0.55F, -0.242F },
            { 0.00F, 0.58F, -0.165F },
            { 0.00F, 0.58F, +0.180F },
            { 0.045F, 0.545F, +0.262F },
        } };
        const std::array<float, 4> frameVNorm{ 0.0F, 0.25F, 0.78F, 1.0F };

        std::array<std::vector<Vector2>, 4> frameOutlines;
        for (size_t r = 0; r < 4; ++r) {
            frameOutlines[r] = RoundedRectOutline(
                kHalfWidth - frameRings[r].inset,
                kHalfLength - frameRings[r].inset,
                frameRings[r].radius,
                kPointsPerCorner);
        }

        // Build per-quad so the bottom edge (between corner 2 end and corner 3 start) uses the bottom port strip UV!
        // In RoundedRectOutline with kPointsPerCorner=10:
        //   corner 0: 0..9   (+X,+Y)
        //   corner 1: 10..19 (-X,+Y)
        //   corner 2: 20..29 (-X,-Y) -> index 29 is bottom-left straight start (x = -halfW + r, y = -halfL)
        //   corner 3: 30..39 (+X,-Y) -> index 30 is bottom-right straight end  (x = +halfW - r, y = -halfL)
        const int bottomEdgeIdx = 3 * kPointsPerCorner - 1; // quad from 29 to 30 is the flat bottom edge!
        for (size_t r = 0; r < 3; ++r) {
            for (int i = 0; i < kOutlineSteps; ++i) {
                const int next = (i + 1) % kOutlineSteps;
                const auto& pL0 = frameOutlines[r][i];
                const auto& pL1 = frameOutlines[r][next];
                const auto& pU0 = frameOutlines[r + 1][i];
                const auto& pU1 = frameOutlines[r + 1][next];

                Vector2 uvL0, uvL1, uvU0, uvU1;
                if (i == bottomEdgeIdx) {
                    // Bottom edge USB-C & speaker grille strip: u in [0.76, 0.98], v in [0.36, 0.48].
                    // Viewing bottom edge with front (+Z) up: left is -X (u=0.76), right is +X (u=0.98).
                    const float vLo = 0.36F + frameVNorm[r] * 0.12F;
                    const float vHi = 0.36F + frameVNorm[r + 1] * 0.12F;
                    uvL0 = { 0.76F, vLo };
                    uvL1 = { 0.98F, vLo };
                    uvU0 = { 0.76F, vHi };
                    uvU1 = { 0.98F, vHi };
                } else {
                    // Gunmetal mid-frame strip: u in [0.76, 0.98], v in [0.02, 0.18].
                    const float u0 = 0.76F + (static_cast<float>(i) / kOutlineSteps) * 0.22F;
                    const float u1 = 0.76F + (static_cast<float>(i + 1) / kOutlineSteps) * 0.22F;
                    const float vLo = 0.02F + frameVNorm[r] * 0.16F;
                    const float vHi = 0.02F + frameVNorm[r + 1] * 0.16F;
                    uvL0 = { u0, vLo };
                    uvL1 = { u1, vLo };
                    uvU0 = { u0, vHi };
                    uvU1 = { u1, vHi };
                }

                const auto base = static_cast<uint16_t>(mesh.vertices.size());
                mesh.vertices.emplace_back(pL0.u, pL0.v + kGripOffset, frameRings[r].z);
                mesh.vertices.emplace_back(pL1.u, pL1.v + kGripOffset, frameRings[r].z);
                mesh.vertices.emplace_back(pU1.u, pU1.v + kGripOffset, frameRings[r + 1].z);
                mesh.vertices.emplace_back(pU0.u, pU0.v + kGripOffset, frameRings[r + 1].z);
                mesh.uv.push_back(uvL0);
                mesh.uv.push_back(uvL1);
                mesh.uv.push_back(uvU1);
                mesh.uv.push_back(uvU0);

                mesh.triangles.emplace_back(base, static_cast<uint16_t>(base + 1), static_cast<uint16_t>(base + 2));
                mesh.triangles.emplace_back(base, static_cast<uint16_t>(base + 2), static_cast<uint16_t>(base + 3));
            }
        }

        // 3) Front glass bezel chamfer & front cap (rings 5 -> 6 -> cap at z = +kHalfThick), mapped to FrontBezelUV.
        const std::array<RingDef, 2> frontRings{ {
            { 0.045F, 0.545F, +0.262F },
            { 0.105F, 0.490F, +kHalfThick },
        } };
        std::array<uint16_t, 2> frontStarts{};
        for (size_t r = 0; r < 2; ++r) {
            frontStarts[r] = static_cast<uint16_t>(mesh.vertices.size());
            const auto pts = RoundedRectOutline(
                kHalfWidth - frontRings[r].inset,
                kHalfLength - frontRings[r].inset,
                frontRings[r].radius,
                kPointsPerCorner);
            for (const auto& p : pts) {
                mesh.vertices.emplace_back(p.u, p.v + kGripOffset, frontRings[r].z);
                mesh.uv.push_back(FrontBezelUV(p.u, p.v));
            }
        }
        AppendStrip(mesh, frontStarts[0], frontStarts[1], kOutlineSteps, false);

        const auto frontCenterIdx = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.emplace_back(0.0F, kGripOffset, kHalfThick);
        mesh.uv.push_back(FrontBezelUV(0.0F, 0.0F));
        for (uint16_t i = 0; i < kOutlineSteps; ++i) {
            const uint16_t next = static_cast<uint16_t>((i + 1) % kOutlineSteps);
            mesh.triangles.emplace_back(frontCenterIdx, static_cast<uint16_t>(frontStarts[1] + i), static_cast<uint16_t>(frontStarts[1] + next));
        }

        // 4) Right-side physical buttons (from front view, +X edge):
        //    Upper volume rocker + lower power button.
        AddSideButton(mesh, +1.85F, 0.88F, 0.078F, kHalfWidth, 0.072F); // Volume rocker
        AddSideButton(mesh, +0.18F, 0.44F, 0.078F, kHalfWidth, 0.072F); // Power key

        return mesh;
    }

    struct PanelStep { float inset; float z; };

    void AddRearPanel(Mesh& mesh, float cx, float cy, float halfW, float halfH, float radius,
        const std::array<PanelStep, 3>& steps, Vector2 uvCenter, Vector2 uvHalfSize)
    {
        auto panelUV = [&](float dx, float dy) -> Vector2 {
            return { uvCenter.u - dx / halfW * uvHalfSize.u, uvCenter.v - dy / halfH * uvHalfSize.v };
        };
        auto addRing = [&](const PanelStep& step) {
            const auto start = static_cast<uint16_t>(mesh.vertices.size());
            for (const auto& p : RoundedRectOutline(halfW - step.inset, halfH - step.inset,
                     radius - step.inset, kPointsPerCorner)) {
                mesh.vertices.emplace_back(cx + p.u, cy + p.v + kGripOffset, step.z);
                mesh.uv.push_back(panelUV(p.u, p.v));
            }
            return start;
        };
        const auto base = addRing(steps[0]);
        const auto shoulder = addRing(steps[1]);
        const auto bevel = addRing(steps[2]);
        AppendStrip(mesh, base, shoulder, kOutlineSteps, true);
        AppendStrip(mesh, addRing(steps[1]), bevel, kOutlineSteps, true);
        const auto top = addRing(steps[2]);
        AppendCap(mesh, base, kOutlineSteps, { cx, cy + kGripOffset, steps[0].z }, uvCenter, false);
        AppendCap(mesh, top, kOutlineSteps, { cx, cy + kGripOffset, steps[2].z }, uvCenter, true);
    }

    struct OpticStep { float radiusRatio; float zOffset; float uvRatio; };

    template <size_t N>
    void AddRearOptic(Mesh& mesh, float cx, float cy, float z, float radius,
        Vector2 uvCenter, float uvRadius, const std::array<OpticStep, N>& steps, float domeOffset)
    {
        constexpr uint16_t kSegments = 48;
        std::array<uint16_t, N> starts{};
        for (size_t r = 0; r < steps.size(); ++r) {
            starts[r] = static_cast<uint16_t>(mesh.vertices.size());
            const auto& step = steps[r];
            for (uint16_t i = 0; i < kSegments; ++i) {
                const float angle = i / static_cast<float>(kSegments) * 2.0F * std::numbers::pi_v<float>;
                const float dx = std::cos(angle);
                const float dy = std::sin(angle);
                mesh.vertices.emplace_back(cx + dx * radius * step.radiusRatio,
                    cy + dy * radius * step.radiusRatio + kGripOffset, z + step.zOffset);
                mesh.uv.emplace_back(uvCenter.u - dx * uvRadius * step.uvRatio,
                    uvCenter.v - dy * uvRadius * step.uvRatio);
            }
            if (r > 0) {
                AppendStrip(mesh, starts[r - 1], starts[r], kSegments, true);
            }
        }
        AppendCap(mesh, starts.front(), kSegments, { cx, cy + kGripOffset, z }, uvCenter, false);
        AppendCap(mesh, starts.back(), kSegments, { cx, cy + kGripOffset, z + domeOffset }, uvCenter, true);
    }

    Mesh BuildCameraMesh()
    {
        Mesh mesh;

        // Back view, with +X at the left and +Y up.
        constexpr float kIslandCx = +1.08F;
        constexpr float kIslandCy = +3.52F;
        constexpr float kIslandHalfW = 1.06F;
        constexpr float kIslandHalfH = 1.18F;
        constexpr float kIslandRadius = 0.42F;
        // The entire Deco footprint is inside the original flat cap's curved perimeter.
        // Bury the skirt in the glass; the visible shoulder and top keep their original heights.
        constexpr float kIslandTopZ = kBackCapZ - 0.078F;
        AddRearPanel(mesh, kIslandCx, kIslandCy, kIslandHalfW, kIslandHalfH, kIslandRadius, {{
            { 0.000F, kBackCapZ + 0.012F },
            { 0.025F, kBackCapZ - 0.055F },
            { 0.075F, kIslandTopZ },
        }}, { 0.63F, 0.75F }, { 0.11F, 0.23F });

        constexpr float pillCx = kIslandCx + 0.42F;
        constexpr float pillCy = kIslandCy;
        constexpr float pillTopZ = kIslandTopZ - 0.014F;
        AddRearPanel(mesh, pillCx, pillCy, 0.43F, 0.90F, 0.42F, {{
            { 0.000F, kIslandTopZ + 0.002F },
            { 0.006F, kIslandTopZ - 0.009F },
            { 0.016F, pillTopZ },
        }}, { 0.81F, 0.86F }, { 0.05F, 0.11F });

        constexpr std::array<OpticStep, 6> lens{{
            { 1.000F,  0.000F, 1.000F },
            { 0.960F, -0.024F, 0.930F },
            { 0.790F, -0.024F, 0.780F },
            { 0.725F, -0.010F, 0.710F },
            { 0.510F, -0.015F, 0.500F },
            { 0.260F, -0.018F, 0.256F },
        }};
        for (float dy : { +0.46F, -0.46F }) {
            AddRearOptic(mesh, pillCx, pillCy + dy, pillTopZ + 0.002F, 0.365F,
                { 0.86F, 0.62F }, 0.094F, lens, -0.019F);
        }

        constexpr float auxCx = kIslandCx - 0.50F;
        constexpr std::array<OpticStep, 4> aux{{
            { 1.00F,  0.000F, 1.00F },
            { 0.94F, -0.009F, 0.93F },
            { 0.83F, -0.014F, 0.82F },
            { 0.55F, -0.015F, 0.54F },
        }};
        AddRearOptic(mesh, auxCx, pillCy + 0.46F, kIslandTopZ + 0.002F, 0.185F,
            { 0.93F, 0.80F }, 0.048F, aux, -0.016F);
        AddRearOptic(mesh, auxCx, pillCy - 0.46F, kIslandTopZ + 0.002F, 0.185F,
            { 0.93F, 0.925F }, 0.048F, aux, -0.016F);

        return mesh;
    }

    Mesh BuildScreenMesh()
    {
        Mesh mesh;

        // Ultra-slim uniform full-screen bezel matching the v0.6.6 HUD chassis.
        constexpr float kScreenHalfW = 2.31F;
        constexpr float kScreenTop = +4.94F;
        constexpr float kScreenBot = -4.90F;
        constexpr float kScreenCenterY = (kScreenTop + kScreenBot) * 0.5F; // +0.02F
        constexpr float kScreenHalfL = (kScreenTop - kScreenBot) * 0.5F;   //  4.92F
        constexpr float kScreenRadius = 0.42F;

        const auto pts = RoundedRectOutline(kScreenHalfW, kScreenHalfL, kScreenRadius, kPointsPerCorner);
        for (const auto& p : pts) {
            mesh.vertices.emplace_back(p.u, kScreenCenterY + p.v + kGripOffset, kScreenZ);
            // Strictly linear, undistorted [0, 1] x [0, 1] UV: top-left (0, 0), bottom-right (1, 1).
            mesh.uv.emplace_back(
                0.5F + p.u / (2.0F * kScreenHalfW),
                0.5F - p.v / (2.0F * kScreenHalfL));
        }

        const auto centerIdx = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.emplace_back(0.0F, kScreenCenterY + kGripOffset, kScreenZ);
        mesh.uv.emplace_back(0.5F, 0.5F);

        for (uint16_t i = 0; i < kOutlineSteps; ++i) {
            const uint16_t next = static_cast<uint16_t>((i + 1) % kOutlineSteps);
            mesh.triangles.emplace_back(centerIdx, i, next);
        }

        return mesh;
    }

    void FitThirdPersonGrip(Mesh& mesh)
    {
        // Verified third-person grip transform from v0.6.0:
        // Equivalent to 180-deg rotation around Z + translation; preserves winding and +Z screen normal.
        for (auto& point : mesh.vertices) {
            point.x = -point.x;
            point.y = 1.50F - point.y;
            point.z += 0.35F;
        }
    }

    std::vector<ShapeSpec> BuildAllShapes(bool thirdPerson)
    {
        std::vector<ShapeSpec> specs;
        specs.push_back(ShapeSpec{
            "ScalerPhoneCase",
            "Case.dds",
            "Case_n.dds",
            0.85F,
            92.0F,
            Vector3{ 0.92F, 0.94F, 0.98F },
            false,
            Color4{ 0.0F, 0.0F, 0.0F, 1.0F },
            0.0F,
            BuildCaseMesh(),
        });
        specs.push_back(ShapeSpec{
            "ScalerPhoneCamera",
            "Case.dds",
            "Case_n.dds",
            1.35F,
            140.0F,
            Vector3{ 0.95F, 0.97F, 1.00F },
            false,
            Color4{ 0.0F, 0.0F, 0.0F, 1.0F },
            0.0F,
            BuildCameraMesh(),
        });
        specs.push_back(ShapeSpec{
            "ScalerPhoneScreen",
            "Screen.dds",
            "Flat_n.dds",
            0.0F,
            80.0F,
            Vector3{ 1.0F, 1.0F, 1.0F },
            true,
            Color4{ 0.24F, 0.24F, 0.24F, 1.0F },
            0.35F,
            BuildScreenMesh(),
        });

        constexpr float kHandsetScale = 1.20F;
        constexpr float kR11PlanarScale = 1.20F;
        constexpr float kR11FirstPersonPivotY = 4.44F;
        for (auto& spec : specs) {
            for (auto& point : spec.mesh.vertices) {
                point.x *= kHandsetScale;
                point.y *= kHandsetScale;
                point.z *= kHandsetScale;

                // FitThirdPersonGrip maps this pivot to -2.94 in the 3P frame.
                point.x *= kR11PlanarScale;
                point.y = kR11FirstPersonPivotY + kR11PlanarScale * (point.y - kR11FirstPersonPivotY);
            }
        }

        if (thirdPerson) {
            for (auto& spec : specs) {
                FitThirdPersonGrip(spec.mesh);
            }
        }
        return specs;
    }

    bool UsesTruePbr(const ShapeSpec& spec, bool pbrMode)
    {
        return pbrMode && (spec.name == "ScalerPhoneCase" || spec.name == "ScalerPhoneCamera");
    }

    void AddSurface(NifFile& file, const ShapeSpec& spec, bool pbrMode)
    {
        auto* shape = file.CreateShapeFromData(spec.name, &spec.mesh.vertices, &spec.mesh.triangles, &spec.mesh.uv);
        if (!shape) {
            throw std::runtime_error("Failed to create Skyrim SE BSTriShape: " + spec.name);
        }
        if (spec.name == "ScalerPhoneCamera") {
            // Keep the transplanted module's stepped bevels and optical rings crisp.
            file.CalcNormalsForShape(shape, true, true, 16.0F);
        } else {
            file.CalcNormalsForShape(shape, !spec.ownEmit);
        }
        file.CalcTangentsForShape(shape);

        // The library's minimum-sphere fit can miss vertices on the scaled 1P meshes.
        auto low = spec.mesh.vertices.front();
        auto high = low;
        for (const auto& point : spec.mesh.vertices) {
            low.x = std::min(low.x, point.x);
            low.y = std::min(low.y, point.y);
            low.z = std::min(low.z, point.z);
            high.x = std::max(high.x, point.x);
            high.y = std::max(high.y, point.y);
            high.z = std::max(high.z, point.z);
        }
        const auto center = (low + high) * 0.5F;
        double radius = 0.0;
        for (const auto& point : spec.mesh.vertices) {
            radius = std::max(radius, std::hypot(static_cast<double>(point.x) - center.x,
                static_cast<double>(point.y) - center.y, static_cast<double>(point.z) - center.z));
        }
        shape->SetBounds(BoundingSphere(center, std::nextafter(static_cast<float>(radius),
            std::numeric_limits<float>::infinity())));

        const bool pbr = UsesTruePbr(spec, pbrMode);
        const auto& textureRoot = pbr ? kPbrTextureRoot : kTextureRoot;
        auto diffuse = textureRoot + spec.diffuse;
        auto normal = textureRoot + spec.normal;
        file.SetTextureSlot(shape, diffuse, 0);
        file.SetTextureSlot(shape, normal, 1);

        auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
        if (!shader) {
            throw std::runtime_error("Missing BSLightingShaderProperty on " + spec.name);
        }
        shader->textureClampMode = CLAMP_S_CLAMP_T;
        if (pbr) {
            auto rmaos = kPbrTextureRoot + "Case_rmaos.dds";
            file.SetTextureSlot(shape, rmaos, 5);
            shader->SetShaderType(BSLSP_DEFAULT);
            shader->shaderFlags1 = kPbrFlags1;
            shader->shaderFlags2 = kPbrFlags2;
            shader->SetEmissiveColor(Color4{ 0.0F, 0.0F, 0.0F, 1.0F });
            shader->SetEmissiveMultiple(1.0F);
            shader->SetSpecularStrength(1.0F);
            shader->SetGlossiness(0.04F);
            shader->SetSpecularColor(Vector3{ 1.0F, 1.0F, 1.0F });
            return;
        }

        shader->SetSpecularColor(spec.specularColor);
        shader->SetSpecularStrength(spec.specularStrength);
        shader->SetGlossiness(spec.glossiness);
        if (spec.ownEmit) {
            shader->shaderFlags1 = SLSF1_OWN_EMIT | SLSF1_ZBUFFER_TEST;
            shader->shaderFlags2 = SLSF2_ZBUFFER_WRITE;
            shader->SetEmissiveColor(spec.emissiveColor);
            shader->SetEmissiveMultiple(spec.emissiveMultiple);
        } else {
            shader->shaderFlags1 |= SLSF1_SPECULAR;
            shader->shaderFlags1 &= ~SLSF1_OWN_EMIT;
        }
    }

    void VerifyInventoryMarker(const BSInvMarker* marker, const std::filesystem::path& path, bool thirdPerson)
    {
        const auto expectedZ = thirdPerson ? kInventoryRotationZ3P : kInventoryRotationZ1P;
        if (!marker || marker->name.get() != "INV" || marker->rotationX != kInventoryRotationX
            || marker->rotationY != kInventoryRotationY || marker->rotationZ != expectedZ
            || marker->zoom != kInventoryZoom) {
            throw std::runtime_error("Missing or incorrect BSInvMarker on " + path.string());
        }
    }

    void VerifyGeometry(const std::string& name, bool screen, const std::vector<Vector3>& vertices,
        const std::vector<Triangle>& faces)
    {
        // Weld coincident positions for this check only. Render vertices remain split at UV and normal seams.
        std::map<std::tuple<float, float, float>, size_t> positions;
        std::vector<size_t> welded;
        for (const auto& p : vertices) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                throw std::runtime_error("Non-finite vertex in " + name);
            }
            welded.push_back(positions.try_emplace({ p.x, p.y, p.z }, positions.size()).first->second);
        }
        std::map<std::pair<size_t, size_t>, size_t> openEdges;
        std::vector<std::vector<size_t>> neighbors(faces.size());
        std::vector<double> volume6(faces.size());
        for (size_t i = 0; i < faces.size(); ++i) {
            const auto& face = faces[i];
            const auto& a = vertices.at(face.p1);
            const auto& b = vertices.at(face.p2);
            const auto& c = vertices.at(face.p3);
            const auto area = (b - a).cross(c - a);
            if (area.length() <= 1e-6F || (screen && area.z <= 0.0F)) {
                throw std::runtime_error("Degenerate or backward-facing triangle in " + name);
            }
            if (screen) {
                continue;
            }
            const auto origin = vertices.front();
            volume6[i] = (a - origin).dot((b - origin).cross(c - origin));
            const std::array ids{ welded[face.p1], welded[face.p2], welded[face.p3] };
            for (size_t j = 0; j < ids.size(); ++j) {
                if (!openEdges.emplace(std::pair{ ids[j], ids[(j + 1) % ids.size()] }, i).second) {
                    throw std::runtime_error("Non-manifold or inconsistent edge winding in " + name);
                }
            }
        }
        for (const auto& [edge, face] : openEdges) {
            const auto other = openEdges.find({ edge.second, edge.first });
            if (other == openEdges.end()) {
                throw std::runtime_error("Open shell or inconsistent edge winding in " + name);
            }
            neighbors[face].push_back(other->second);
        }
        if (screen) {
            return;
        }
        size_t shells = 0;
        std::vector<bool> visited(faces.size());
        for (size_t first = 0; first < faces.size(); ++first) {
            if (visited[first]) {
                continue;
            }
            ++shells;
            std::vector<size_t> pending{ first };
            visited[first] = true;
            double signedVolume6 = 0.0;
            while (!pending.empty()) {
                const auto face = pending.back();
                pending.pop_back();
                signedVolume6 += volume6[face];
                for (const auto next : neighbors[face]) {
                    if (!visited[next]) {
                        visited[next] = true;
                        pending.push_back(next);
                    }
                }
            }
            if (signedVolume6 <= 0.0) {
                throw std::runtime_error("Shell has non-positive signed volume in " + name);
            }
        }
        // Chassis plus two buttons, or deco/pill plus four optics.
        if (shells != (name == "ScalerPhoneCase" ? 3 : 6)) {
            throw std::runtime_error("Unexpected number of closed shells in " + name);
        }
    }

    void Verify(const std::filesystem::path& path, bool thirdPerson, bool pbrMode)
    {
        NifFile file(path);
        if (!file.IsValid() || file.HasUnknown() || !file.GetHeader().GetVersion().IsSSE() || !file.IsSSECompatible()) {
            throw std::runtime_error("Generated NIF did not reload as a compatible Skyrim SE NIF: " + path.string());
        }
        auto* root = dynamic_cast<BSFadeNode*>(file.GetRootNode());
        if (!root || root->name.get() != "ScalerPhoneHandset") {
            throw std::runtime_error("Missing or invalid BSFadeNode root");
        }
        const NiStringExtraData* attachment = nullptr;
        const BSInvMarker* inventory = nullptr;
        for (const auto& ref : root->extraDataRefs) {
            const auto* extra = file.GetHeader().GetBlock(ref);
            if (const auto* str = dynamic_cast<const NiStringExtraData*>(extra); str && !attachment) {
                attachment = str;
            } else if (const auto* marker = dynamic_cast<const BSInvMarker*>(extra); marker && !inventory) {
                inventory = marker;
            } else {
                throw std::runtime_error("Unexpected or duplicate extra data on the root");
            }
        }
        if (!attachment || attachment->name.get() != "Prn" || attachment->stringData.get() != kWeaponNode) {
            throw std::runtime_error("Missing or invalid Prn=WeaponDagger metadata");
        }
        VerifyInventoryMarker(inventory, path, thirdPerson);

        const auto shapes = file.GetShapes();
        const auto expectedSpecs = BuildAllShapes(thirdPerson);
        if (shapes.size() != expectedSpecs.size()) {
            throw std::runtime_error("Unexpected shape count in " + path.filename().string());
        }

        std::vector<NiShader*> seenShaders;
        size_t totalVerts = 0;
        size_t totalTris = 0;
        Vector3 minBound{ 1e9F, 1e9F, 1e9F };
        Vector3 maxBound{ -1e9F, -1e9F, -1e9F };

        for (size_t idx = 0; idx < shapes.size(); ++idx) {
            auto* shape = shapes[idx];
            const auto& spec = expectedSpecs[idx];
            auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
            if (!shader) {
                throw std::runtime_error("Missing shader on " + shape->name.get());
            }
            if (std::find(seenShaders.begin(), seenShaders.end(), shader) != seenShaders.end()) {
                throw std::runtime_error("Shapes must not share the same BSLightingShaderProperty instance");
            }
            seenShaders.push_back(shader);

            const bool pbr = UsesTruePbr(spec, pbrMode);
            const auto& textureRoot = pbr ? kPbrTextureRoot : kTextureRoot;
            std::array<std::string, 9> expectedTextures{};
            expectedTextures[0] = textureRoot + spec.diffuse;
            expectedTextures[1] = textureRoot + spec.normal;
            if (pbr) {
                expectedTextures[5] = kPbrTextureRoot + "Case_rmaos.dds";
            }
            for (uint32_t slot = 0; slot < expectedTextures.size(); ++slot) {
                std::string texture;
                if (!file.GetTextureSlot(shape, texture, slot) || texture != expectedTextures[slot]) {
                    throw std::runtime_error("Incorrect texture slot " + std::to_string(slot) + " in " + spec.name);
                }
            }

            std::vector<Triangle> faces;
            shape->GetTriangles(faces);
            const auto* vertices = file.GetVertsForShape(shape);
            const auto* uv = file.GetUvsForShape(shape);
            if (shape->name.get() != spec.name || !vertices || vertices->size() != spec.mesh.vertices.size()
                || !uv || uv->size() != vertices->size() || faces.size() != spec.mesh.triangles.size()) {
                throw std::runtime_error("Incorrect topology in " + shape->name.get());
            }

            const uint32_t flags1 = spec.ownEmit ? 0x80400000U : (pbr ? kPbrFlags1 : 0x82000301U);
            const uint32_t flags2 = spec.ownEmit ? 0x00000001U : (pbr ? kPbrFlags2 : 0x00008001U);
            const auto specularColor = shader->GetSpecularColor();
            const auto expectedSpecular = pbr ? Vector3{ 1.0F, 1.0F, 1.0F } : spec.specularColor;
            const auto emissiveColor = shader->GetEmissiveColor(); // SSE serializes only RGB.
            if (shader->GetShaderType() != BSLSP_DEFAULT || shader->textureClampMode != CLAMP_S_CLAMP_T
                || shader->shaderFlags1 != flags1 || shader->shaderFlags2 != flags2
                || shader->GetSpecularStrength() != (pbr ? 1.0F : spec.specularStrength)
                || shader->GetGlossiness() != (pbr ? 0.04F : spec.glossiness)
                || specularColor.x != expectedSpecular.x || specularColor.y != expectedSpecular.y
                || specularColor.z != expectedSpecular.z
                || emissiveColor.r != spec.emissiveColor.r || emissiveColor.g != spec.emissiveColor.g
                || emissiveColor.b != spec.emissiveColor.b
                || shader->GetEmissiveMultiple() != (spec.ownEmit ? spec.emissiveMultiple : 1.0F)) {
                throw std::runtime_error("Incorrect lighting material parameters in " + spec.name);
            }

            // Round-trip vertex & UV bounds verification.
            for (size_t i = 0; i < vertices->size(); ++i) {
                const auto& v = (*vertices)[i];
                const auto& u = (*uv)[i];
                const auto delta = v - spec.mesh.vertices[i];
                if (delta.length() > 0.02F || std::abs(u.u - spec.mesh.uv[i].u) > 0.002F
                    || std::abs(u.v - spec.mesh.uv[i].v) > 0.002F) {
                    throw std::runtime_error("NIF vertex or UV failed round-trip in " + spec.name);
                }
                if (u.u < -0.001F || u.u > 1.001F || u.v < -0.001F || u.v > 1.001F) {
                    throw std::runtime_error("UV out of [0, 1] bounds in " + spec.name);
                }
                minBound.x = std::min(minBound.x, v.x);
                minBound.y = std::min(minBound.y, v.y);
                minBound.z = std::min(minBound.z, v.z);
                maxBound.x = std::max(maxBound.x, v.x);
                maxBound.y = std::max(maxBound.y, v.y);
                maxBound.z = std::max(maxBound.z, v.z);
            }

            VerifyGeometry(spec.name, spec.ownEmit, *vertices, faces);

            totalVerts += vertices->size();
            totalTris += faces.size();
            std::cout << "  [OK] " << path.filename().string() << " :: " << spec.name
                      << " (" << vertices->size() << " verts, " << faces.size() << " tris)\n";
        }

        std::cout << "  [TOTAL] " << path.filename().string()
                  << ": " << totalVerts << " verts, " << totalTris << " tris, bounds X["
                  << std::fixed << std::setprecision(2) << minBound.x << ", " << maxBound.x
                  << "] Y[" << minBound.y << ", " << maxBound.y
                  << "] Z[" << minBound.z << ", " << maxBound.z << "]\n";
    }

    void ExportObj(NifFile& file, const std::filesystem::path& objPath)
    {
        if (objPath.has_parent_path()) {
            std::filesystem::create_directories(objPath.parent_path());
        }
        std::ofstream out(objPath);
        if (!out) {
            throw std::runtime_error("Failed to open OBJ output: " + objPath.string());
        }
        out << "# ScalerPhone handset mesh. VT uses Skyrim's top-left UV origin.\n"
            << std::setprecision(std::numeric_limits<float>::max_digits10);
        size_t vOffset = 1;
        for (auto* shape : file.GetShapes()) {
            const auto* verts = file.GetVertsForShape(shape);
            const auto* uvs = file.GetUvsForShape(shape);
            const auto* norms = file.GetNormalsForShape(shape);
            std::vector<Triangle> tris;
            shape->GetTriangles(tris);
            if (!verts || !uvs || !norms || uvs->size() != verts->size() || norms->size() != verts->size()) {
                throw std::runtime_error("Missing OBJ geometry attributes in " + shape->name.get());
            }
            out << "o " << shape->name.get() << "\n";
            out << "g " << shape->name.get() << "\n";
            out << "usemtl " << shape->name.get() << "\n";
            for (const auto& v : *verts) {
                out << "v " << v.x << " " << v.y << " " << v.z << "\n";
            }
            for (const auto& t : *uvs) {
                out << "vt " << t.u << " " << t.v << "\n";
            }
            for (const auto& n : *norms) {
                out << "vn " << n.x << " " << n.y << " " << n.z << "\n";
            }
            for (const auto& f : tris) {
                const size_t a = vOffset + f.p1;
                const size_t b = vOffset + f.p2;
                const size_t c = vOffset + f.p3;
                out << "f " << a << "/" << a << "/" << a << " "
                    << b << "/" << b << "/" << b << " "
                    << c << "/" << c << "/" << c << "\n";
            }
            vOffset += verts->size();
        }
        out.close();
        if (!out) {
            throw std::runtime_error("Failed to write OBJ: " + objPath.string());
        }
        std::cout << "  [EXPORT] " << objPath.string() << "\n";
    }

    void Inspect(const std::filesystem::path& path)
    {
        NifFile file(path);
        auto* root = file.GetRootNode();
        if (!file.IsValid() || !root) {
            throw std::runtime_error("Could not read NIF root: " + path.string());
        }
        const auto filename = path.filename();
        const bool thirdPerson = filename == "Handset.nif";
        const bool isHandset = thirdPerson || filename == "Handset1stPerson.nif";
        const BSInvMarker* inventory = nullptr;
        std::cout << filename.string() << ": " << root->GetBlockName()
                  << ", name=" << root->name.get()
                  << ", SSE=" << file.IsSSECompatible()
                  << ", shapes=" << file.GetShapes().size() << "\n";
        for (const auto& ref : root->extraDataRefs) {
            const auto* extra = file.GetHeader().GetBlock(ref);
            if (const auto* str = dynamic_cast<const NiStringExtraData*>(extra)) {
                std::cout << "  ExtraData: " << str->name.get() << "=" << str->stringData.get() << "\n";
            } else if (const auto* marker = dynamic_cast<const BSInvMarker*>(extra)) {
                if (isHandset && inventory) {
                    throw std::runtime_error("Duplicate BSInvMarker on " + path.string());
                }
                inventory = marker;
                std::cout << "  BSInvMarker: name=" << marker->name.get()
                          << ", rotX=" << marker->rotationX << ", rotY=" << marker->rotationY
                          << ", rotZ=" << marker->rotationZ << ", zoom=" << marker->zoom << "\n";
            }
        }
        if (isHandset) {
            VerifyInventoryMarker(inventory, path, thirdPerson);
            std::cout << "  [VERIFIED] BSInvMarker for " << (thirdPerson ? "3P" : "1P") << " handset\n";
        }
        for (auto* shape : file.GetShapes()) {
            std::vector<Triangle> tris;
            shape->GetTriangles(tris);
            const auto* verts = file.GetVertsForShape(shape);
            std::string diff, norm, rmaos;
            file.GetTextureSlot(shape, diff, 0);
            file.GetTextureSlot(shape, norm, 1);
            file.GetTextureSlot(shape, rmaos, 5);
            const auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
            const auto emissiveColor = shader ? shader->GetEmissiveColor() : Color4{};
            std::cout << "  Shape " << shape->name.get()
                      << ": verts=" << (verts ? verts->size() : 0)
                      << ", tris=" << tris.size()
                      << ", diff=" << diff << ", norm=" << norm << ", rmaos=" << rmaos
                      << ", ownEmit=" << (shader && bool(shader->shaderFlags1 & SLSF1_OWN_EMIT))
                      << ", spec=" << (shader ? shader->GetSpecularStrength() : 0.0F)
                      << ", gloss=" << (shader ? shader->GetGlossiness() : 0.0F)
                      << ", emissiveColor=(" << emissiveColor.r << "," << emissiveColor.g << "," << emissiveColor.b << ")"
                      << ", emissiveMult=" << (shader ? shader->GetEmissiveMultiple() : 0.0F)
                      << std::hex << ", sf1=0x" << (shader ? shader->shaderFlags1 : 0U)
                      << ", sf2=0x" << (shader ? shader->shaderFlags2 : 0U) << std::dec << "\n";
        }
    }
}

int wmain(int argc, wchar_t** argv)
{
    const auto first = argc > 1 ? std::wstring_view(argv[1]) : std::wstring_view{};
    const bool inspect = argc > 2 && first == L"--inspect";
    const bool exportObj = (argc == 3 || argc == 4) && first == L"--export-obj";
    const bool pbr = argc == 3 && std::wstring_view(argv[2]) == L"--pbr";
    const bool build = !first.empty() && !first.starts_with(L"--") && (argc == 2 || pbr);
    if (!build && !inspect && !exportObj) {
        std::cerr << "Usage:\n"
                  << "  ScalerPhoneRedesignMesh <package_root> [--pbr]\n"
                  << "  ScalerPhoneRedesignMesh --inspect <NIF...>\n"
                  << "  ScalerPhoneRedesignMesh --export-obj <output_dir>\n"
                  << "  ScalerPhoneRedesignMesh --export-obj <in.nif> <out.obj>\n";
        return 2;
    }
    try {
        if (inspect) {
            for (int i = 2; i < argc; ++i) {
                Inspect(argv[i]);
            }
            return 0;
        }
        if (exportObj) {
            if (argc == 4) {
                NifFile file(argv[2]);
                if (!file.IsValid()) {
                    throw std::runtime_error("Failed to load NIF for OBJ export");
                }
                ExportObj(file, argv[3]);
            } else {
                NifFile file;
                file.Create(NiVersion::getSSE());
                for (const auto& spec : BuildAllShapes(false)) {
                    VerifyGeometry(spec.name, spec.ownEmit, spec.mesh.vertices, spec.mesh.triangles);
                    AddSurface(file, spec, false);
                }
                ExportObj(file, std::filesystem::path(argv[2]) / "Handset_back_preview.obj");
            }
            return 0;
        }
        const auto directory = std::filesystem::path(argv[1]) / "meshes" / "ScalerPhone";
        std::filesystem::create_directories(directory);
        for (const bool thirdPerson : { true, false }) {
            NifFile file;
            file.Create(NiVersion::getSSE());
            auto root = std::make_unique<BSFadeNode>();
            root->name.get() = "ScalerPhoneHandset";
            auto* rootNode = root.get();
            file.GetHeader().ReplaceBlock(file.GetBlockID(file.GetRootNode()), std::move(root));

            auto attachment = std::make_unique<NiStringExtraData>();
            attachment->name.get() = "Prn";
            attachment->stringData.get() = kWeaponNode;
            file.AssignExtraData(rootNode, std::move(attachment));

            // The WEAP WNAM inventory preview loads the first-person model.
            auto marker = std::make_unique<BSInvMarker>();
            marker->name.get() = "INV";
            marker->rotationX = kInventoryRotationX;
            marker->rotationY = kInventoryRotationY;
            marker->rotationZ = thirdPerson ? kInventoryRotationZ3P : kInventoryRotationZ1P;
            marker->zoom = kInventoryZoom;
            file.AssignExtraData(rootNode, std::move(marker));

            const auto specs = BuildAllShapes(thirdPerson);
            for (const auto& spec : specs) {
                AddSurface(file, spec, pbr);
            }

            const auto path = directory / (thirdPerson ? "Handset.nif" : "Handset1stPerson.nif");
            // Preserve the enclosing spheres computed from the final vertices in AddSurface.
            if (file.Save(path, NifSaveOptions{ .optimize = false }) != 0) {
                throw std::runtime_error("Failed to write " + path.filename().string());
            }
            Verify(path, thirdPerson, pbr);
        }
    } catch (const std::exception& error) {
        std::cerr << "ERROR: " << error.what() << "\n";
        return 1;
    }
    return 0;
}
