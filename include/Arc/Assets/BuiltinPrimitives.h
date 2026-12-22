#pragma once
#include <Arc/Assets/Model.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace Arc::Assets {
enum class BuiltinPrimitive { Cube, Sphere, Cylinder, Capsule, Plane };
inline constexpr std::array<std::string_view, 5> builtinPrimitiveNames{
    "Cube", "Sphere", "Cylinder", "Capsule", "Plane"};
[[nodiscard]] inline Core::Uuid builtinPrimitiveId(BuiltinPrimitive kind) {
  static const std::array ids{
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000001"),
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000002"),
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000003"),
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000004"),
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000005")};
  const auto index = static_cast<unsigned>(kind);
  return index < ids.size() ? ids[index] : Core::Uuid{};
}
[[nodiscard]] inline Core::Uuid builtinPrimitiveMaterialId() {
  static const auto id =
      *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000010");
  return id;
}
[[nodiscard]] inline bool isBuiltinPrimitiveResource(Core::Uuid id) {
  if (id == builtinPrimitiveMaterialId())
    return true;
  for (unsigned i = 0; i < 5; ++i)
    if (id == builtinPrimitiveId(static_cast<BuiltinPrimitive>(i)))
      return true;
  return false;
}
[[nodiscard]] inline const ModelAsset &builtinPrimitiveModel() {
  static const auto model = [] {
    ModelAsset m;
    m.id = *Core::Uuid::parse("a14b0000-0000-4000-8000-000000000020");
    ModelMaterial material;
    material.id = builtinPrimitiveMaterialId();
    m.materials.push_back(material);
    constexpr float pi = 3.14159265358979323846F;
    for (unsigned kind = 0; kind < 5; ++kind) {
      ModelMesh mesh;
      mesh.id = builtinPrimitiveId(static_cast<BuiltinPrimitive>(kind));
      const auto triangle = [&](ModelVertex a, ModelVertex b, ModelVertex c) {
        const auto cross =
            glm::cross(b.position - a.position, c.position - a.position);
        if (glm::length(cross) < 1e-8F)
          return;
        if (glm::dot(cross, a.normal + b.normal + c.normal) < 0)
          std::swap(b, c);
        for (auto v : {a, b, c}) {
          mesh.indices.push_back(static_cast<ModelIndex>(mesh.vertices.size()));
          mesh.vertices.push_back(v);
        }
      };
      const auto quad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                            glm::vec3 normal) {
        triangle({a, normal, {0, 0}}, {b, normal, {1, 0}}, {c, normal, {1, 1}});
        triangle({a, normal, {0, 0}}, {c, normal, {1, 1}}, {d, normal, {0, 1}});
      };
      if (kind == 0)
        for (int axis = 0; axis < 3; ++axis)
          for (float sign : {-1.F, 1.F}) {
            glm::vec3 n(0), u(0), v(0);
            n[axis] = sign;
            u[(axis + 1) % 3] = .5F;
            v[(axis + 2) % 3] = .5F;
            const auto c = n * .5F;
            quad(c - u - v, c + u - v, c + u + v, c - u + v, n);
          }
      else if (kind == 4)
        quad({-.5F, 0, -.5F}, {-.5F, 0, .5F}, {.5F, 0, .5F}, {.5F, 0, -.5F},
             {0, 1, 0});
      else if (kind == 2) {
        for (int i = 0; i < 32; ++i) {
          float a = 2 * pi * i / 32, b = 2 * pi * (i + 1) / 32;
          const glm::vec3 na(std::cos(a), 0, std::sin(a)),
              nb(std::cos(b), 0, std::sin(b));
          const auto p = na * .5F, q = nb * .5F;
          triangle({p + glm::vec3(0, -.5F, 0), na, {float(i) / 32, 1}},
                   {q + glm::vec3(0, -.5F, 0), nb, {float(i + 1) / 32, 1}},
                   {q + glm::vec3(0, .5F, 0), nb, {float(i + 1) / 32, 0}});
          triangle({p + glm::vec3(0, -.5F, 0), na, {float(i) / 32, 1}},
                   {q + glm::vec3(0, .5F, 0), nb, {float(i + 1) / 32, 0}},
                   {p + glm::vec3(0, .5F, 0), na, {float(i) / 32, 0}});
          for (float y : {-.5F, .5F}) {
            const glm::vec3 n(0, y * 2, 0);
            triangle({{0, y, 0}, n, {.5F, .5F}},
                     {p + glm::vec3(0, y, 0), n, {p.x + .5F, p.z + .5F}},
                     {q + glm::vec3(0, y, 0), n, {q.x + .5F, q.z + .5F}});
          }
        }
      } else {
        const int rows = kind == 3 ? 17 : 16;
        const auto vertex = [&](int row, int col) {
          const int latitude = kind == 3 && row > 8 ? row - 1 : row;
          const float t = pi * latitude / 16, p = 2 * pi * col / 32;
          const glm::vec3 n(std::sin(t) * std::cos(p), std::cos(t),
                            std::sin(t) * std::sin(p));
          auto position = n * .5F;
          if (kind == 3)
            position.y += row <= 8 ? .5F : -.5F;
          return ModelVertex{position, n, {float(col) / 32, float(row) / rows}};
        };
        for (int row = 0; row < rows; ++row)
          for (int col = 0; col < 32; ++col) {
            const auto a = vertex(row, col), b = vertex(row, col + 1),
                       c = vertex(row + 1, col + 1), d = vertex(row + 1, col);
            triangle(a, b, c);
            triangle(a, c, d);
          }
      }
      mesh.bounds.minimum = glm::vec3(1e9F);
      mesh.bounds.maximum = glm::vec3(-1e9F);
      for (const auto &v : mesh.vertices) {
        mesh.bounds.minimum = glm::min(mesh.bounds.minimum, v.position);
        mesh.bounds.maximum = glm::max(mesh.bounds.maximum, v.position);
      }
      mesh.submeshes.push_back(
          {0, static_cast<std::uint32_t>(mesh.indices.size()), 0, mesh.bounds});
      ModelNode node;
      node.name = builtinPrimitiveNames[kind];
      node.mesh = static_cast<int>(kind);
      m.nodes.push_back(node);
      m.meshes.push_back(std::move(mesh));
    }
    return m;
  }();
  return model;
}
[[nodiscard]] inline const ModelMesh *builtinPrimitiveMesh(Core::Uuid id) {
  for (unsigned i = 0; i < 5; ++i)
    if (id == builtinPrimitiveId(static_cast<BuiltinPrimitive>(i)))
      return &builtinPrimitiveModel().meshes[i];
  return nullptr;
}
// Virtual records validate references without entering the project database or
// Assets directory.
[[nodiscard]] inline const AssetRecord *builtinPrimitiveRecord(Core::Uuid id) {
  if (!isBuiltinPrimitiveResource(id))
    return nullptr;
  static const auto records = [] {
    std::array<AssetRecord, 6> result{};
    for (unsigned i = 0; i < 6; ++i) {
      auto &r = result[i];
      r.id = i < 5 ? builtinPrimitiveId(static_cast<BuiltinPrimitive>(i))
                   : builtinPrimitiveMaterialId();
      r.type = i < 5 ? AssetType::Mesh : AssetType::Material;
      r.status = AssetImportStatus::Ready;
      r.importer = "BuiltinPrimitive";
      r.importerVersion = 1;
    }
    return result;
  }();
  for (const auto &r : records)
    if (r.id == id)
      return &r;
  return nullptr;
}
} // namespace Arc::Assets
