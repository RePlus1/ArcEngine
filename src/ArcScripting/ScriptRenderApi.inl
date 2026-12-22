// Component proxies hold identities only. Resolve the component again on every call.
template<class Visit>
static bool materialField(Core::SurfaceMaterial& value, std::string_view key, Visit visit)
{
    using M = Scene::MaterialOverrides;
    if (key == "mode") return visit(M::Mode, value.mode);
    if (key == "base_color") return visit(M::BaseColor, value.baseColor);
    if (key == "emissive") return visit(M::Emissive, value.emissive);
    if (key == "metallic") return visit(M::Metallic, value.metallic);
    if (key == "roughness") return visit(M::Roughness, value.roughness);
    if (key == "normal_scale") return visit(M::NormalScale, value.normalScale);
    if (key == "occlusion") return visit(M::Occlusion, value.occlusion);
    if (key == "toon_bands") return visit(M::ToonBands, value.toonBands);
    if (key == "alpha_mode") return visit(M::AlphaMode, value.alphaMode);
    if (key == "alpha_cutoff") return visit(M::AlphaCutoff, value.alphaCutoff);
    if (key == "double_sided") return visit(M::DoubleSided, value.doubleSided);
    if (key == "base_texture") return visit(M::BaseTexture, value.baseTexture);
    if (key == "normal_texture") return visit(M::NormalTexture, value.normalTexture);
    if (key == "metallic_roughness_texture") return visit(M::MetallicRoughnessTexture, value.metallicRoughnessTexture);
    if (key == "occlusion_texture") return visit(M::OcclusionTexture, value.occlusionTexture);
    if (key == "emissive_texture") return visit(M::EmissiveTexture, value.emissiveTexture);
    return false;
}

static std::string resourceText(Core::Uuid id)
{
    return id.isValid() ? id.toString() : std::string{};
}

template<class T>
bool readRenderValue(sol::object input, T& value)
{
    if constexpr (std::is_same_v<T, Core::Uuid>) {
        if (input.get_type() != sol::type::string) return false;
        const auto text = input.as<std::string>();
        if (text.empty()) { value = {}; return true; }
        const auto id = Core::Uuid::parse(text);
        auto& r = config_.renderResources;
        if (!id || !id->isValid() || !r) return false;
        if (!r->textures.contains(*id) && r->loadSurface) r->loadSurface(*r, *id);
        if (!r->textures.contains(*id)) return false;
        value = *id;
    } else if constexpr (std::is_same_v<T, bool>) {
        if (input.get_type() != sol::type::boolean) return false;
        value = input.as<bool>();
    } else if constexpr (std::is_arithmetic_v<T>) {
        if (input.get_type() != sol::type::number) return false;
        const double n = input.as<double>();
        if (!std::isfinite(n) || std::abs(n) > 100000 || (std::is_integral_v<T> && std::trunc(n) != n)) return false;
        value = static_cast<T>(n);
    } else {
        if (!input.is<sol::table>()) return false;
        auto table = input.as<sol::table>();
        for (int i = 0; i < value.length(); ++i)
            if (!readRenderValue(table.raw_get<sol::object>(std::string(1, "rgba"[i])), value[i])) return false;
    }
    return true;
}

template<class T>
sol::object renderValue(const T& value)
{
    if constexpr (std::is_same_v<T, Core::Uuid>) return sol::make_object(lua_, resourceText(value));
    else if constexpr (std::is_arithmetic_v<T>) return sol::make_object(lua_, value);
    else {
        auto table = lua_.create_table();
        for (int i = 0; i < value.length(); ++i) table[std::string(1, "rgba"[i])] = value[i];
        return sol::make_object(lua_, table);
    }
}

void bindRenderProxy(sol::table& proxy, Scene::Entity target, const std::string& name,
                     std::function<bool()> valid)
{
    const auto nil = [this] { return sol::make_object(lua_, sol::nil); };
    if (name == "Light") {
        using Light = Scene::LightComponent;
        const auto property = [this, &proxy, valid, target, nil](std::string key, auto member) {
            registerMethod(proxy, "get_" + key, [this, target, member, valid, nil] {
                return valid() ? renderValue(scene_.getComponent<Light>(target).*member) : nil();
            });
            registerMethod(proxy, "set_" + key, [this, target, member, valid](sol::object input) {
                if (!valid()) return false;
                auto& light = scene_.getComponent<Light>(target);
                auto next = light;
                if (!readRenderValue(input, next.*member) || !Scene::validLight(next)) return false;
                light = next;
                return true;
            });
        };
        property("enabled", &Light::enabled);
        property("type", &Light::type);
        property("color", &Light::color);
        property("intensity", &Light::intensity);
        property("range", &Light::range);
        registerMethod(proxy, "get_angles", [this, target, valid, nil] {
            if (!valid()) return nil();
            const auto& light = scene_.getComponent<Light>(target);
            return sol::make_object(lua_, lua_.create_table_with("inner", light.innerAngle, "outer", light.outerAngle));
        });
        registerMethod(proxy, "set_angles", [this, target, valid](sol::object inner, sol::object outer) {
            if (!valid()) return false;
            auto& light = scene_.getComponent<Light>(target);
            auto next = light;
            if (!readRenderValue(inner, next.innerAngle) || !readRenderValue(outer, next.outerAngle)
                || !Scene::validLight(next)) return false;
            light = next;
            return true;
        });
        return;
    }

    using Mesh = Scene::MeshRendererComponent;
    const auto mesh = [this, target, valid]() -> Mesh* {
        return valid() ? &scene_.getComponent<Mesh>(target) : nullptr;
    };
    const bool sprite = name == "Sprite";
    const auto count = [this, mesh, valid, sprite]() -> int {
        if (sprite) return valid() ? 1 : 0;
        const auto* m = mesh();
        if (!m) return 0;
        if (Assets::builtinPrimitiveMesh(m->meshAsset)) return 1;
        if (auto& r = config_.renderResources; r && r->defaults.contains(m->meshAsset))
            return static_cast<int>(r->defaults.at(m->meshAsset).size());
        return 0;
    };
    const auto slotIndex = [this, count](sol::object input) {
        int slot = 0;
        return readRenderValue(input, slot) && slot >= 1 && slot <= count() ? slot - 1 : -1;
    };
    const auto surface = [this](Core::Uuid id) -> const Core::SurfaceMaterial* {
        static const Core::SurfaceMaterial fallback;
        if (!id.isValid() || id == Assets::builtinPrimitiveMaterialId()) return &fallback;
        auto& r = config_.renderResources;
        if (!r) return nullptr;
        if (!r->materials.contains(id) && r->loadSurface) r->loadSurface(*r, id);
        const auto it = r->materials.find(id);
        return it == r->materials.end() ? nullptr : &it->second;
    };
    if (!sprite) {
        registerMethod(proxy, "is_enabled", [mesh] { auto* m = mesh(); return m && m->enabled; });
        registerMethod(proxy, "set_enabled", [mesh](sol::object enabled) {
            auto* m = mesh();
            if (!m || enabled.get_type() != sol::type::boolean) return false;
            m->enabled = enabled.as<bool>();
            return true;
        });
    }
    const auto readSlot = [this, target, sprite, mesh](int i) {
        return sprite ? scene_.getComponent<Scene::SpriteComponent>(target).material : mesh()->binding(i);
    };
    const auto writeSlot = [this, target, sprite, mesh](int i, const Scene::MaterialBinding& value) {
        if (!sprite) return mesh()->setBinding(i, value);
        if (!value.parameters.valid()) return false;
        scene_.getComponent<Scene::SpriteComponent>(target).material = value;
        return true;
    };
    registerMethod(proxy, "slot_count", count);
    registerMethod(proxy, "get_material", [this, readSlot, slotIndex, nil](sol::object slot) {
        const int i = slotIndex(slot);
        return i < 0 ? nil() : renderValue(readSlot(i).materialAsset);
    });
    registerMethod(proxy, "set_material", [readSlot, writeSlot, slotIndex, surface](sol::object slot, sol::object input) {
        const int i = slotIndex(slot);
        if (i < 0 || input.get_type() != sol::type::string) return false;
        const auto text = input.as<std::string>();
        const auto id = text.empty() ? std::optional(Core::Uuid{}) : Core::Uuid::parse(text);
        if (!id || (!text.empty() && !id->isValid()) || !surface(*id)) return false;
        auto binding = readSlot(i);
        binding.materialAsset = *id;
        return writeSlot(i, binding);
    });
    registerMethod(proxy, "get_parameter", [this, mesh, sprite, target, readSlot, slotIndex, surface, nil](sol::object slot, sol::object key) {
        const int i = slotIndex(slot);
        auto result = std::make_tuple(nil(), false);
        if (i < 0 || key.get_type() != sol::type::string) return result;
        auto binding = readSlot(i);
        auto id = binding.materialAsset;
        if (!sprite && !id.isValid() && !Assets::builtinPrimitiveMesh(mesh()->meshAsset))
            id = config_.renderResources->defaults.at(mesh()->meshAsset)[i];
        const auto field = key.as<std::string>();
        auto read = [this, &result](auto, auto& v) { std::get<0>(result) = renderValue(v); return true; };
        if (!materialField(binding.parameters.values, field, [&](auto bit, auto& v) {
            if (binding.parameters.mask & bit) { std::get<1>(result) = true; read(bit, v); }
            return true;
        })) return result;
        if (!std::get<1>(result)) {
            if (const auto* base = surface(id)) {
                auto copy = *base;
                if (sprite && !id.isValid()) {
                    const auto& s = scene_.getComponent<Scene::SpriteComponent>(target);
                    copy.alphaMode = s.alphaMode;
                    copy.alphaCutoff = s.alphaCutoff;
                    copy.doubleSided = s.doubleSided;
                }
                materialField(copy, field, read);
            }
        }
        return result;
    });
    const auto change = [this, readSlot, writeSlot, slotIndex](sol::object slot, sol::object key, sol::object input, bool reset) {
        const int i = slotIndex(slot);
        if (i < 0 || key.get_type() != sol::type::string) return false;
        auto binding = readSlot(i);
        auto& params = binding.parameters;
        if (!materialField(params.values, key.as<std::string>(), [&](auto bit, auto& v) {
            if (reset) params.mask &= ~bit;
            else {
                if (!readRenderValue(input, v)) return false;
                params.mask |= bit;
            }
            return true;
        })) return false;
        params.values = params.apply({});
        return writeSlot(i, binding);
    };
    registerMethod(proxy, "set_parameter", [change](sol::object slot, sol::object key, sol::object input) {
        return change(slot, key, input, false);
    });
    registerMethod(proxy, "reset_parameter", [change](sol::object slot, sol::object key) {
        return change(slot, key, {}, true);
    });
}
