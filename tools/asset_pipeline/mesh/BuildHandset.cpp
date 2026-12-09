#include <NifFile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace
{
    using namespace nifly;
    constexpr float halfWidth = 2.48F;
    constexpr float halfLength = 5.12F;
    constexpr float gripOffset = 3.70F;
    constexpr float caseTop = 0.29F;
    constexpr float screenHeight = 0.302F;
    constexpr int pointsPerCorner = 5;
    constexpr int outlineSteps = 4 * pointsPerCorner;
    const std::string textureRoot = "textures\\ScalerPhone\\";
    const std::array shapeNames{ "ScalerPhoneCase", "ScalerPhoneScreen" };
    const std::array textureNames{ "Case.dds", "Screen.dds" };
    constexpr auto weaponNode = "WeaponDagger";

    struct Mesh
    {
        std::vector<Vector3> vertices;
        std::vector<Vector2> uv;
        std::vector<Triangle> triangles;
    };

    std::array<Vector2, outlineSteps> Outline(float width, float length, float radius)
    {
        std::array<Vector2, outlineSteps> corners;
        const std::array centers{
            Vector2{ width - radius, length - radius }, Vector2{ radius - width, length - radius },
            Vector2{ radius - width, radius - length }, Vector2{ width - radius, radius - length },
        };
        for (int corner = 0; corner < 4; ++corner) {
            for (int point = 0; point < pointsPerCorner; ++point) {
                const float angle = (corner + float(point) / (pointsPerCorner - 1)) * std::numbers::pi_v<float> / 2.0F;
                const auto center = centers[corner];
                corners[corner * pointsPerCorner + point] = { center.u + std::cos(angle) * radius,
                    center.v + std::sin(angle) * radius };
            }
        }
        return corners;
    }

    void AddRing(Mesh& mesh, float width, float length, float radius, float z)
    {
        for (const auto point : Outline(width, length, radius)) {
            mesh.vertices.emplace_back(point.u, point.v + gripOffset, z);
            mesh.uv.emplace_back(0.5F + point.u / (2 * width), 0.5F - point.v / (2 * length));
        }
    }

    void Cap(Mesh& mesh, uint16_t start, float z, bool front)
    {
        const auto center = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.emplace_back(0.0F, gripOffset, z);
        mesh.uv.emplace_back(0.5F, 0.5F);
        for (uint16_t index = 0; index < outlineSteps; ++index) {
            const auto next = static_cast<uint16_t>(start + (index + 1) % outlineSteps);
            const auto current = static_cast<uint16_t>(start + index);
            mesh.triangles.emplace_back(center, front ? current : next, front ? next : current);
        }
    }

    Mesh Case()
    {
        Mesh mesh;
        AddRing(mesh, halfWidth - 0.10F, halfLength - 0.10F, 0.48F, -caseTop);
        AddRing(mesh, halfWidth, halfLength, 0.58F, -0.19F);
        AddRing(mesh, halfWidth, halfLength, 0.58F, 0.19F);
        AddRing(mesh, halfWidth - 0.10F, halfLength - 0.10F, 0.48F, caseTop);
        for (uint16_t lower = 0; lower < 3 * outlineSteps; lower += outlineSteps) {
            const uint16_t upper = lower + outlineSteps;
            for (uint16_t index = 0; index < outlineSteps; ++index) {
                const uint16_t next = (index + 1) % outlineSteps;
                mesh.triangles.emplace_back(lower + index, lower + next, upper + next);
                mesh.triangles.emplace_back(lower + index, upper + next, upper + index);
            }
        }
        Cap(mesh, 0, -caseTop, false);
        Cap(mesh, 3 * outlineSteps, caseTop, true);
        return mesh;
    }

    Mesh Screen()
    {
        Mesh mesh;
        AddRing(mesh, halfWidth - 0.23F, halfLength - 0.26F, 0.40F, screenHeight);
        Cap(mesh, 0, screenHeight, true);
        return mesh;
    }

    void FitThirdPersonGrip(Mesh& mesh)
    {
        // Extend the phone toward the knuckles and leave the lower edge in the grip.
        // Keep the screen on the same side of the weapon's attachment plane.
        for (auto& point : mesh.vertices) {
            point.x = -point.x;
            point.y = 1.50F - point.y;
            point.z += 0.35F;
        }
    }

    void AddSurface(NifFile& file, size_t index, const Mesh& mesh)
    {
        auto* shape = file.CreateShapeFromData(shapeNames[index], &mesh.vertices, &mesh.triangles, &mesh.uv);
        if (!shape) {
            throw std::runtime_error("Failed to create Skyrim SE BSTriShape");
        }
        file.CalcNormalsForShape(shape, true);
        file.CalcTangentsForShape(shape);
        auto diffuse = textureRoot + textureNames[index];
        auto normal = textureRoot + "Flat_n.dds";
        file.SetTextureSlot(shape, diffuse, 0);
        file.SetTextureSlot(shape, normal, 1);
        auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
        if (!shader) {
            throw std::runtime_error("Missing handset lighting shader");
        }
        shader->SetSpecularStrength(index == 0 ? 0.28F : 0.10F);
        shader->textureClampMode = CLAMP_S_CLAMP_T;
        if (index == 1) {
            shader->shaderFlags1 |= SLSF1_OWN_EMIT;
            shader->SetEmissiveColor(Color4{ 0.22F, 0.18F, 0.22F, 1.0F });
            shader->SetEmissiveMultiple(0.30F);
        } else {
            shader->shaderFlags1 &= ~SLSF1_OWN_EMIT;
        }
    }

    void Verify(const std::filesystem::path& path, bool thirdPerson)
    {
        NifFile file(path);
        if (!file.IsValid() || file.HasUnknown() || !file.GetHeader().GetVersion().IsSSE() || !file.IsSSECompatible()) {
            throw std::runtime_error("Generated NIF did not reload as a compatible Skyrim SE NIF");
        }
        auto* root = dynamic_cast<BSFadeNode*>(file.GetRootNode());
        const auto attachments = file.GetChildren<NiStringExtraData>(root, true);
        if (!root || attachments.size() != 1 || attachments.front()->name.get() != "Prn"
            || attachments.front()->stringData.get() != weaponNode) {
            throw std::runtime_error("Missing weapon attachment metadata on the BSFadeNode root");
        }
        const auto shapes = file.GetShapes();
        std::array meshes{ Case(), Screen() };
        if (thirdPerson) {
            for (auto& mesh : meshes) {
                FitThirdPersonGrip(mesh);
            }
        }
        if (shapes.size() != meshes.size()) {
            throw std::runtime_error("Unexpected surface count");
        }
        for (size_t index = 0; index < shapes.size(); ++index) {
            auto* shape = shapes[index];
            const auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
            std::string diffuse, normal;
            file.GetTextureSlot(shape, diffuse, 0);
            file.GetTextureSlot(shape, normal, 1);
            std::vector<Triangle> faces;
            shape->GetTriangles(faces);
            const auto* vertices = file.GetVertsForShape(shape);
            const auto* uv = file.GetUvsForShape(shape);
            const auto& expected = meshes[index];
            if (shape->name.get() != shapeNames[index] || diffuse != textureRoot + textureNames[index]
                || normal != textureRoot + "Flat_n.dds" || !vertices || vertices->size() != expected.vertices.size()
                || !uv || uv->size() != vertices->size() || faces.size() != expected.triangles.size()) {
                throw std::runtime_error("Incorrect texture references or topology in " + shape->name.get());
            }
            if (!shader || shader->textureClampMode != CLAMP_S_CLAMP_T
                || bool(shader->shaderFlags1 & SLSF1_OWN_EMIT) != (index == 1)
                || (index == 1 && std::abs(shader->GetEmissiveMultiple() - 0.30F) > 0.001F)) {
                throw std::runtime_error("Incorrect lighting material in " + shape->name.get());
            }
            for (size_t i = 0; i < vertices->size(); ++i) {
                const auto delta = (*vertices)[i] - expected.vertices[i];
                if (delta.length() > 0.02F || std::abs((*uv)[i].u - expected.uv[i].u) > 0.001F
                    || std::abs((*uv)[i].v - expected.uv[i].v) > 0.001F) {
                    throw std::runtime_error("NIF vertex or UV failed round trip");
                }
            }
            for (const auto& face : faces) {
                const auto area = ((*vertices)[face.p2] - (*vertices)[face.p1]).cross(
                    (*vertices)[face.p3] - (*vertices)[face.p1]);
                if (area.length() <= 0.0001F || (index == 1 && area.z <= 0.0F)) {
                    throw std::runtime_error("NIF contains a degenerate or backward-facing screen triangle");
                }
            }
            std::cout << path.filename().string() << " " << shapeNames[index] << ": "
                      << vertices->size() << " vertices, " << faces.size() << " triangles\n";
        }
        if (file.GetShader(shapes[0]) == file.GetShader(shapes[1])) {
            throw std::runtime_error("The case and screen require independent materials");
        }
    }

    void Inspect(const std::filesystem::path& path)
    {
        NifFile file(path);
        auto* root = file.GetRootNode();
        if (!file.IsValid() || !root) {
            throw std::runtime_error("Could not read NIF root");
        }
        std::cout << path.filename().string() << ": " << root->GetBlockName() << ", flags="
                  << root->flags << ", collision=" << !root->collisionRef.IsEmpty() << '\n';
        for (const auto& ref : root->extraDataRefs) {
            const auto* extra = file.GetHeader().GetBlock(ref);
            if (const auto* string = dynamic_cast<const NiStringExtraData*>(extra)) {
                std::cout << "  " << string->name.get() << "=" << string->stringData.get() << '\n';
            }
        }
        std::cout << "  root=" << root->name.get() << '\n';
        for (auto* shape : file.GetShapes()) {
            std::string diffuse;
            file.GetTextureSlot(shape, diffuse, 0);
            const auto* uv = file.GetUvsForShape(shape);
            const auto* shader = dynamic_cast<BSLightingShaderProperty*>(file.GetShader(shape));
            std::vector<Triangle> faces;
            shape->GetTriangles(faces);
            std::cout << "  " << shape->name.get() << ", triangles=" << faces.size() << ", diffuse=" << diffuse;
            if (shader) std::cout << ", emission=" << shader->GetEmissiveMultiple();
            if (uv && !uv->empty()) {
                auto minU = uv->front().u, maxU = minU, minV = uv->front().v, maxV = minV;
                for (const auto& point : *uv) {
                    minU = std::min(minU, point.u);
                    maxU = std::max(maxU, point.u);
                    minV = std::min(minV, point.v);
                    maxV = std::max(maxV, point.v);
                }
                std::cout << ", UV=[" << minU << ',' << maxU << "] x [" << minV << ',' << maxV << ']';
            }
            std::cout << '\n';
        }
    }
}

int wmain(int argc, wchar_t** argv)
{
    const bool inspect = argc > 2 && std::wstring_view(argv[1]) == L"--inspect";
    const bool verify = argc == 4 && std::wstring_view(argv[1]) == L"--verify-handset";
    if (!inspect && !verify && (argc != 2 || std::wstring_view(argv[1]).starts_with(L"--"))) {
        std::cerr << "Usage: ScalerPhoneMesh <package root>, --inspect <NIF...>, or --verify-handset <third-person NIF> <first-person NIF>\n";
        return 2;
    }
    try {
        if (inspect) {
            for (int index = 2; index < argc; ++index) {
                Inspect(argv[index]);
            }
            return 0;
        }
        if (verify) {
            Verify(argv[2], true);
            Verify(argv[3], false);
            std::cout << "PASS both handset NIFs: names, screen UVs, topology, independent shader and texture slots\n";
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
            attachment->stringData.get() = weaponNode;
            file.AssignExtraData(rootNode, std::move(attachment));
            std::array meshes{ Case(), Screen() };
            for (size_t index = 0; index < meshes.size(); ++index) {
                if (thirdPerson) {
                    FitThirdPersonGrip(meshes[index]);
                }
                AddSurface(file, index, meshes[index]);
            }
            const auto path = directory / (thirdPerson ? "Handset.nif" : "Handset1stPerson.nif");
            if (file.Save(path) != 0) {
                throw std::runtime_error("Failed to write " + path.filename().string());
            }
            Verify(path, thirdPerson);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
