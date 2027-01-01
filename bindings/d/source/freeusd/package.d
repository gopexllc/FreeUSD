module freeusd;

import core.stdc.string : strlen;
import freeusd.c;
import std.conv : to;
import std.exception : enforce;
import std.string : fromStringz, toStringz;

class FreeUsdException : Exception {
    this(string message, string file = __FILE__, size_t line = __LINE__) {
        super(message, file, line);
    }
}

struct PhysicsMassSample {
    float density;
    float[3] centerOfMass;
}

struct PhysicsSceneSample {
    float[3] gravityDirection;
    float gravityMagnitude;
}

struct PhysicsRigidBodySample {
    float mass;
    bool hasKinematicEnabled;
    bool kinematicEnabled;
}

struct PhysicsCollisionSample {
    bool collisionEnabled;
}

struct PhysicsFixedJointSample {
    string body0Path;
    string body1Path;
    bool jointEnabled;
}

struct LuxDistantLightSample {
    float intensity;
    float[3] color;
    float angle;
}

struct LuxSphereLightSample {
    float intensity;
    float[3] color;
    float radius;
}

struct LuxRectLightSample {
    float intensity;
    float[3] color;
    float width;
    float height;
}

struct LuxDiskLightSample {
    float intensity;
    float[3] color;
    float radius;
}

struct LuxCylinderLightSample {
    float intensity;
    float[3] color;
    float length;
    float radius;
}

struct LuxDomeLightSample {
    float intensity;
    float[3] color;
    string textureFileAssetPath;
    string textureFormat;
}

struct OpenVDBAssetInfo {
    string filePath;
    string fieldName;
}

struct PreviewSurfaceDiffuseColor {
    float[3] rgb;
}

struct Matrix4d {
    double[16] rowMajor;
}

struct Bounds3d {
    double[3] min;
    double[3] max;
}

enum PrimSpecifierKind {
    default_,
    def,
    class_,
    over
}

struct Stage {
    private FreeusdStage* handle;

    @disable this();
    @disable this(this);

    private this(FreeusdStage* raw) {
        handle = raw;
    }

    ~this() {
        close();
    }

    static Stage open(string path, int sublayerPolicy = RootSublayersDepthFirst) {
        auto raw = freeusd_stage_open_from_root_file_utf8(path.toStringz, sublayerPolicy);
        if (raw is null) {
            throw new FreeUsdException(lastErrorMessage());
        }
        return Stage(raw);
    }

    void close() {
        if (handle !is null) {
            freeusd_stage_free(handle);
            handle = null;
        }
    }

    bool isOpen() const {
        return handle !is null;
    }

    bool primIsValid(string primPath) const {
        ensureOpen();
        return freeusd_stage_prim_is_valid(handle, primPath.toStringz) == 1;
    }

    bool resolvePrimActive(string primPath) const {
        ensureOpen();
        int active = 0;
        auto rc = freeusd_stage_resolve_prim_active(handle, primPath.toStringz, &active);
        check(rc, "resolvePrimActive");
        return active != 0;
    }

    bool resolveHasPrimActiveOpinion(string primPath) const {
        ensureOpen();
        auto rc = freeusd_stage_resolve_has_prim_active_opinion(handle, primPath.toStringz);
        if (rc < 0) {
            check(-rc, "resolveHasPrimActiveOpinion");
        }
        return rc == 1;
    }

    PrimSpecifierKind resolvePrimSpecifierKind(string primPath) const {
        ensureOpen();
        auto rc = freeusd_stage_resolve_prim_specifier_kind(handle, primPath.toStringz);
        if (rc < 0) {
            check(-rc, "resolvePrimSpecifierKind");
        }
        final switch (rc) {
        case PrimSpecifierDefault:
            return PrimSpecifierKind.default_;
        case PrimSpecifierDef:
            return PrimSpecifierKind.def;
        case PrimSpecifierClass:
            return PrimSpecifierKind.class_;
        case PrimSpecifierOver:
            return PrimSpecifierKind.over;
        }
    }

    string resolvePrimKind(string primPath) const {
        ensureOpen();
        auto kind = freeusd_stage_resolve_prim_kind(handle, primPath.toStringz);
        return takeOwnedCString(kind);
    }

    bool resolveHasPrimKind(string primPath) const {
        ensureOpen();
        auto rc = freeusd_stage_resolve_has_prim_kind(handle, primPath.toStringz);
        if (rc < 0) {
            check(-rc, "resolveHasPrimKind");
        }
        return rc == 1;
    }

    Matrix4d computeLocalTransform(string primPath, double time = 1.0) const {
        ensureOpen();
        double[16] rowMajor;
        auto rc = freeusd_stage_compute_local_transform_matrix4d(handle, primPath.toStringz, time, rowMajor.ptr);
        check(rc, "computeLocalTransform");
        return Matrix4d(rowMajor);
    }

    Matrix4d computeLocalToWorldTransform(string primPath, double time = 1.0) const {
        ensureOpen();
        double[16] rowMajor;
        auto rc = freeusd_stage_compute_local_to_world_transform_matrix4d(handle, primPath.toStringz, time, rowMajor.ptr);
        check(rc, "computeLocalToWorldTransform");
        return Matrix4d(rowMajor);
    }

    bool computeImageableVisibility(string primPath, double time = 1.0) const {
        ensureOpen();
        int visible = 0;
        auto rc = freeusd_stage_compute_imageable_visibility(handle, primPath.toStringz, time, &visible);
        check(rc, "computeImageableVisibility");
        return visible != 0;
    }

    string computeImageablePurpose(string primPath, double time = 1.0) const {
        ensureOpen();
        char* purpose = null;
        auto rc = freeusd_stage_compute_imageable_purpose_utf8(handle, primPath.toStringz, time, &purpose);
        check(rc, "computeImageablePurpose");
        return takeOwnedCString(purpose);
    }

    Bounds3d computeBoundableLocalBounds(string primPath, double time = 1.0) const {
        ensureOpen();
        double minX, minY, minZ, maxX, maxY, maxZ;
        auto rc = freeusd_stage_compute_boundable_local_bounds(
            handle, primPath.toStringz, time, &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
        check(rc, "computeBoundableLocalBounds");
        return Bounds3d([minX, minY, minZ], [maxX, maxY, maxZ]);
    }

    Bounds3d computeBoundableWorldBounds(string primPath, double time = 1.0) const {
        ensureOpen();
        double minX, minY, minZ, maxX, maxY, maxZ;
        auto rc = freeusd_stage_compute_boundable_world_bounds(
            handle, primPath.toStringz, time, &minX, &minY, &minZ, &maxX, &maxY, &maxZ);
        check(rc, "computeBoundableWorldBounds");
        return Bounds3d([minX, minY, minZ], [maxX, maxY, maxZ]);
    }

    double readFieldDouble(string primPath, string attrName, double time = 1.0) const {
        ensureOpen();
        double outValue = 0.0;
        auto rc = freeusd_stage_read_field_double(handle, primPath.toStringz, attrName.toStringz, time, &outValue);
        check(rc, "readFieldDouble");
        return outValue;
    }

    string readFieldString(string primPath, string attrName, double time = 1.0) const {
        ensureOpen();
        char* outString = null;
        auto rc = freeusd_stage_read_field_string(handle, primPath.toStringz, attrName.toStringz, time, &outString);
        check(rc, "readFieldString");
        return takeOwnedCString(outString);
    }

    string readMaterialSurfaceShaderPath(string materialPath) const {
        ensureOpen();
        char* shaderPath = null;
        auto rc = freeusd_stage_read_material_surface_shader_path(handle, materialPath.toStringz, &shaderPath);
        check(rc, "readMaterialSurfaceShaderPath");
        return takeOwnedCString(shaderPath);
    }

    PreviewSurfaceDiffuseColor readPreviewSurfaceDiffuseColor(string shaderPath, double time = 1.0) const {
        ensureOpen();
        float[3] rgb;
        auto rc = freeusd_stage_read_preview_surface_diffuse_color(handle, shaderPath.toStringz, time, rgb.ptr);
        check(rc, "readPreviewSurfaceDiffuseColor");
        return PreviewSurfaceDiffuseColor(rgb);
    }

    PreviewSurfaceDiffuseColor readPreviewSurfaceEmissiveColor(string shaderPath, double time = 1.0) const {
        ensureOpen();
        float[3] rgb;
        auto rc = freeusd_stage_read_preview_surface_emissive_color(handle, shaderPath.toStringz, time, rgb.ptr);
        check(rc, "readPreviewSurfaceEmissiveColor");
        return PreviewSurfaceDiffuseColor(rgb);
    }

    float readPreviewSurfaceMetallic(string shaderPath, double time = 1.0) const {
        ensureOpen();
        float value = 0.0f;
        auto rc = freeusd_stage_read_preview_surface_metallic(handle, shaderPath.toStringz, time, &value);
        check(rc, "readPreviewSurfaceMetallic");
        return value;
    }

    float readPreviewSurfaceRoughness(string shaderPath, double time = 1.0) const {
        ensureOpen();
        float value = 0.0f;
        auto rc = freeusd_stage_read_preview_surface_roughness(handle, shaderPath.toStringz, time, &value);
        check(rc, "readPreviewSurfaceRoughness");
        return value;
    }

    float readPreviewSurfaceOpacity(string shaderPath, double time = 1.0) const {
        ensureOpen();
        float value = 0.0f;
        auto rc = freeusd_stage_read_preview_surface_opacity(handle, shaderPath.toStringz, time, &value);
        check(rc, "readPreviewSurfaceOpacity");
        return value;
    }

    string readPreviewSurfaceDiffuseTextureAssetPath(string shaderPath, double time = 1.0) const {
        ensureOpen();
        char* assetPath = null;
        auto rc = freeusd_stage_read_preview_surface_diffuse_texture_asset_path(handle, shaderPath.toStringz, time, &assetPath);
        check(rc, "readPreviewSurfaceDiffuseTextureAssetPath");
        return takeOwnedCString(assetPath);
    }

    string readPreviewSurfaceNormalTextureAssetPath(string shaderPath, double time = 1.0) const {
        ensureOpen();
        char* assetPath = null;
        auto rc = freeusd_stage_read_preview_surface_normal_texture_asset_path(handle, shaderPath.toStringz, time, &assetPath);
        check(rc, "readPreviewSurfaceNormalTextureAssetPath");
        return takeOwnedCString(assetPath);
    }

    string readPreviewSurfaceOcclusionTextureAssetPath(string shaderPath, double time = 1.0) const {
        ensureOpen();
        char* assetPath = null;
        auto rc = freeusd_stage_read_preview_surface_occlusion_texture_asset_path(handle, shaderPath.toStringz, time, &assetPath);
        check(rc, "readPreviewSurfaceOcclusionTextureAssetPath");
        return takeOwnedCString(assetPath);
    }

    string readPreviewSurfaceMetallicTextureAssetPath(string shaderPath, double time = 1.0) const {
        ensureOpen();
        char* assetPath = null;
        auto rc = freeusd_stage_read_preview_surface_metallic_texture_asset_path(handle, shaderPath.toStringz, time, &assetPath);
        check(rc, "readPreviewSurfaceMetallicTextureAssetPath");
        return takeOwnedCString(assetPath);
    }

    string readPreviewSurfaceRoughnessTextureAssetPath(string shaderPath, double time = 1.0) const {
        ensureOpen();
        char* assetPath = null;
        auto rc = freeusd_stage_read_preview_surface_roughness_texture_asset_path(handle, shaderPath.toStringz, time, &assetPath);
        check(rc, "readPreviewSurfaceRoughnessTextureAssetPath");
        return takeOwnedCString(assetPath);
    }

    PhysicsMassSample readPhysicsMass(string primPath, double time = 1.0) const {
        ensureOpen();
        FreeusdPhysicsMassSample raw;
        auto rc = freeusd_stage_read_physics_mass_sample(handle, primPath.toStringz, time, &raw);
        check(rc, "readPhysicsMass");
        return PhysicsMassSample(raw.density, raw.center_of_mass);
    }

    PhysicsSceneSample readPhysicsScene(string scenePath, double time = 1.0) const {
        ensureOpen();
        FreeusdPhysicsSceneSample raw;
        auto rc = freeusd_stage_read_physics_scene_sample(handle, scenePath.toStringz, time, &raw);
        check(rc, "readPhysicsScene");
        return PhysicsSceneSample(raw.gravity_direction, raw.gravity_magnitude);
    }

    PhysicsRigidBodySample readPhysicsRigidBody(string primPath, double time = 1.0) const {
        ensureOpen();
        FreeusdPhysicsRigidBodySample raw;
        auto rc = freeusd_stage_read_physics_rigid_body_sample(handle, primPath.toStringz, time, &raw);
        check(rc, "readPhysicsRigidBody");
        return PhysicsRigidBodySample(raw.mass, raw.has_kinematic_enabled != 0, raw.kinematic_enabled != 0);
    }

    PhysicsCollisionSample readPhysicsCollision(string primPath, double time = 1.0) const {
        ensureOpen();
        FreeusdPhysicsCollisionSample raw;
        auto rc = freeusd_stage_read_physics_collision_sample(handle, primPath.toStringz, time, &raw);
        check(rc, "readPhysicsCollision");
        return PhysicsCollisionSample(raw.collision_enabled != 0);
    }

    PhysicsFixedJointSample readPhysicsFixedJoint(string jointPath, double time = 1.0) const {
        ensureOpen();
        FreeusdPhysicsFixedJointSample raw;
        auto rc = freeusd_stage_read_physics_fixed_joint_sample(handle, jointPath.toStringz, time, &raw);
        check(rc, "readPhysicsFixedJoint");
        scope(exit) {
            if (raw.body0_path_utf8 !is null) {
                freeusd_string_free(raw.body0_path_utf8);
            }
            if (raw.body1_path_utf8 !is null) {
                freeusd_string_free(raw.body1_path_utf8);
            }
        }
        return PhysicsFixedJointSample(
            raw.body0_path_utf8 is null ? "" : fromStringz(raw.body0_path_utf8).idup,
            raw.body1_path_utf8 is null ? "" : fromStringz(raw.body1_path_utf8).idup,
            raw.joint_enabled != 0);
    }

    LuxDistantLightSample readLuxDistantLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxDistantLightSample raw;
        auto rc = freeusd_stage_read_lux_distant_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxDistantLight");
        return LuxDistantLightSample(raw.intensity, raw.color, raw.angle);
    }

    LuxSphereLightSample readLuxSphereLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxSphereLightSample raw;
        auto rc = freeusd_stage_read_lux_sphere_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxSphereLight");
        return LuxSphereLightSample(raw.intensity, raw.color, raw.radius);
    }

    LuxRectLightSample readLuxRectLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxRectLightSample raw;
        auto rc = freeusd_stage_read_lux_rect_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxRectLight");
        return LuxRectLightSample(raw.intensity, raw.color, raw.width, raw.height);
    }

    LuxDiskLightSample readLuxDiskLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxDiskLightSample raw;
        auto rc = freeusd_stage_read_lux_disk_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxDiskLight");
        return LuxDiskLightSample(raw.intensity, raw.color, raw.radius);
    }

    LuxCylinderLightSample readLuxCylinderLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxCylinderLightSample raw;
        auto rc = freeusd_stage_read_lux_cylinder_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxCylinderLight");
        return LuxCylinderLightSample(raw.intensity, raw.color, raw.length, raw.radius);
    }

    LuxDomeLightSample readLuxDomeLight(string lightPath, double time = 1.0) const {
        ensureOpen();
        FreeusdLuxDomeLightSample raw;
        auto rc = freeusd_stage_read_lux_dome_light_sample(handle, lightPath.toStringz, time, &raw);
        check(rc, "readLuxDomeLight");
        scope(exit) {
            if (raw.texture_file_asset_path_utf8 !is null) {
                freeusd_string_free(raw.texture_file_asset_path_utf8);
            }
            if (raw.texture_format_utf8 !is null) {
                freeusd_string_free(raw.texture_format_utf8);
            }
        }
        return LuxDomeLightSample(
            raw.intensity,
            raw.color,
            raw.texture_file_asset_path_utf8 is null ? "" : fromStringz(raw.texture_file_asset_path_utf8).idup,
            raw.texture_format_utf8 is null ? "" : fromStringz(raw.texture_format_utf8).idup);
    }

    OpenVDBAssetInfo readOpenVDBAsset(string assetPath, double time = 1.0) const {
        ensureOpen();
        char* filePath = null;
        char* fieldName = null;
        auto rc = freeusd_stage_read_openvdb_asset_info(handle, assetPath.toStringz, time, &filePath, &fieldName);
        check(rc, "readOpenVDBAsset");
        scope(exit) {
            if (filePath !is null) {
                freeusd_string_free(filePath);
            }
            if (fieldName !is null) {
                freeusd_string_free(fieldName);
            }
        }
        return OpenVDBAssetInfo(
            filePath is null ? "" : fromStringz(filePath).idup,
            fieldName is null ? "" : fromStringz(fieldName).idup);
    }

    private void ensureOpen() const {
        enforce(handle !is null, new FreeUsdException("FreeUSD stage is closed"));
    }
}

string versionString() {
    return borrowedCString(freeusd_version_string());
}

string usdcCrateIdentifier() {
    return borrowedCString(freeusd_usdc_crate_identifier_utf8());
}

string lastErrorMessage() {
    return borrowedCString(freeusd_last_error_message());
}

private void check(int rc, string operation) {
    if (rc != FREEUSD_OK) {
        throw new FreeUsdException(operation ~ " failed (rc=" ~ rc.to!string ~ "): " ~ lastErrorMessage());
    }
}

private string borrowedCString(const(char)* value) {
    if (value is null) {
        return "";
    }
    return fromStringz(value).idup;
}

private string[] pathList(char* p) {
    import std.json : parseJSON;
    if (p is null)
        throw new FreeUsdException(lastErrorMessage());
    string[] out_;
    foreach (v; parseJSON(takeOwnedCString(p)).array)
        out_ ~= v.str;
    return out_;
}

private string takeOwnedCString(char* value) {
    if (value is null) {
        return "";
    }
    scope(exit) freeusd_string_free(value);
    return fromStringz(value).idup;
}

unittest {
    assert(versionString().length > 0);
    assert(usdcCrateIdentifier() == "PXR-USDC");
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/usd_cross_language.usda");
    assert(stage.isOpen);
    assert(stage.primIsValid("/Scene/Child"));
    assert(!stage.primIsValid("/Scene/Missing"));
    assert(stage.readFieldDouble("/Scene/Child", "mass", 1.0) == 2.5);
    assert(stage.readFieldString("/Scene/Child", "label", 1.0) == "hello");
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_kind_active_refs.usda");
    assert(stage.resolveHasPrimKind("/World/RefHost"));
    assert(stage.resolvePrimKind("/World/RefHost") == "component");
    assert(stage.resolveHasPrimActiveOpinion("/World/RefHost"));
    assert(!stage.resolvePrimActive("/World/RefHost"));
    assert(stage.resolvePrimKind("/World/PayloadHost") == "group");
    assert(stage.resolvePrimKind("/World/InheritHost") == "assembly");
    assert(stage.resolvePrimActive("/World/InheritHost"));
    assert(!stage.resolveHasPrimActiveOpinion("/World/InheritHost"));
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_imageable.usda");
    auto l2w = stage.computeLocalToWorldTransform("/World/Cube", 1.0);
    assert(l2w.rowMajor[12] == 1.0);
    assert(l2w.rowMajor[13] == 2.0);
    assert(l2w.rowMajor[14] == 3.0);
    assert(l2w.rowMajor[15] == 1.0);
    assert(!stage.computeImageableVisibility("/World/Cube", 1.0));
    assert(stage.computeImageablePurpose("/World/Cube", 1.0) == "render");
    auto bounds = stage.computeBoundableWorldBounds("/World/Cube", 1.0);
    assert(bounds.min == [0.0, 1.0, 2.0]);
    assert(bounds.max == [2.0, 3.0, 4.0]);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_physics_mass.usda");
    auto mass = stage.readPhysicsMass("/World/Prop", 1.0);
    assert(mass.density == 2.0f);
    assert(mass.centerOfMass[0] == 0.0f);
    assert(mass.centerOfMass[1] == 0.5f);
    assert(mass.centerOfMass[2] == 0.0f);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_physics_scene.usda");
    auto scene = stage.readPhysicsScene("/World/Physics", 1.0);
    assert(scene.gravityDirection[0] == 0.0f);
    assert(scene.gravityDirection[1] == 0.0f);
    assert(scene.gravityDirection[2] == -1.0f);
    assert(scene.gravityMagnitude == 981.0f);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_physics_rigid_body_kinematic.usda");
    auto body = stage.readPhysicsRigidBody("/World/Body", 1.0);
    assert(body.mass == 1.0f);
    assert(body.hasKinematicEnabled);
    assert(body.kinematicEnabled);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_physics_collision.usda");
    auto collision = stage.readPhysicsCollision("/World/Collider", 1.0);
    assert(!collision.collisionEnabled);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_physics_fixed_joint.usda");
    auto joint = stage.readPhysicsFixedJoint("/World/Anchor", 1.0);
    assert(joint.body0Path == "/World/BodyA");
    assert(joint.body1Path == "/World/BodyB");
    assert(joint.jointEnabled);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_lux_distant.usda");
    auto light = stage.readLuxDistantLight("/World/Sun", 1.0);
    assert(light.intensity == 1200.0f);
    assert(light.color[0] == 1.0f);
    assert(light.color[1] == 0.95f);
    assert(light.color[2] == 0.8f);
    assert(light.angle == 0.53f);
}

unittest {
    auto sphereStage = Stage.open("../../tests/fixtures/parity_lux_sphere.usda");
    auto sphere = sphereStage.readLuxSphereLight("/World/Bulb", 1.0);
    assert(sphere.intensity == 500.0f);
    assert(sphere.color[1] == 0.9f);
    assert(sphere.radius == 0.25f);

    auto rectStage = Stage.open("../../tests/fixtures/parity_lux_rect.usda");
    auto rect = rectStage.readLuxRectLight("/World/Panel", 1.0);
    assert(rect.intensity == 1200.0f);
    assert(rect.color[0] == 0.95f);
    assert(rect.width == 2.0f);
    assert(rect.height == 1.0f);

    auto diskStage = Stage.open("../../tests/fixtures/parity_lux_disk.usda");
    auto disk = diskStage.readLuxDiskLight("/World/Softbox", 1.0);
    assert(disk.intensity == 800.0f);
    assert(disk.radius == 0.75f);

    auto cylinderStage = Stage.open("../../tests/fixtures/parity_lux_cylinder.usda");
    auto cylinder = cylinderStage.readLuxCylinderLight("/World/Tube", 1.0);
    assert(cylinder.length == 2.5f);
    assert(cylinder.radius == 0.05f);

    auto domeStage = Stage.open("../../tests/fixtures/parity_lux_dome.usda");
    auto dome = domeStage.readLuxDomeLight("/World/Sky", 1.0);
    assert(dome.intensity == 1.0f);
    assert(dome.textureFileAssetPath == "textures/sky.hdr");
    assert(dome.textureFormat == "latlong");
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_vol_openvdb.usda");
    auto asset = stage.readOpenVDBAsset("/World/Smoke", 1.0);
    assert(asset.filePath == "volumes/smoke.vdb");
    assert(asset.fieldName == "density");
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_shade_preview.usda");
    auto shaderPath = stage.readMaterialSurfaceShaderPath("/World/Looks/Material");
    assert(shaderPath == "/World/Looks/Material/PreviewSurface");
    auto diffuse = stage.readPreviewSurfaceDiffuseColor(shaderPath, 1.0);
    assert(diffuse.rgb[0] == 0.8f);
    assert(diffuse.rgb[1] == 0.2f);
    assert(diffuse.rgb[2] == 0.1f);
    assert(stage.readPreviewSurfaceMetallic(shaderPath, 1.0) == 0.5f);
    assert(stage.readPreviewSurfaceRoughness(shaderPath, 1.0) == 0.3f);
    assert(stage.readPreviewSurfaceOpacity(shaderPath, 1.0) == 1.0f);
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_shade_texture.usda");
    auto shaderPath = stage.readMaterialSurfaceShaderPath("/World/Looks/Material");
    auto texturePath = stage.readPreviewSurfaceDiffuseTextureAssetPath(shaderPath, 1.0);
    assert(texturePath == "textures/albedo.png");
}

unittest {
    auto stage = Stage.open("../../tests/fixtures/parity_shade_pbr_textures.usda");
    auto shaderPath = "/World/Looks/Material/PreviewSurface";
    auto emissive = stage.readPreviewSurfaceEmissiveColor(shaderPath, 1.0);
    assert(emissive.rgb[0] == 0.1f);
    assert(stage.readPreviewSurfaceNormalTextureAssetPath(shaderPath, 1.0) == "textures/normal.png");
    assert(stage.readPreviewSurfaceOcclusionTextureAssetPath(shaderPath, 1.0) == "textures/ao.png");
    assert(stage.readPreviewSurfaceMetallicTextureAssetPath(shaderPath, 1.0) == "textures/metallic.png");
    assert(stage.readPreviewSurfaceRoughnessTextureAssetPath(shaderPath, 1.0) == "textures/roughness.png");
}

/// A stage composed by the spec-driven composition engine (freeusd::compose).
final class ComposedStage {
    private FreeusdComposedStage* handle;

    private this(FreeusdComposedStage* handle) {
        this.handle = handle;
    }

    ~this() {
        close();
    }

    /// Open a .usda, .usdc or .usdz root layer.
    static ComposedStage open(string path, bool loadPayloads = true) {
        auto h = freeusd_composed_stage_open_utf8(path.toStringz, loadPayloads ? 1 : 0);
        if (h is null) {
            throw new FreeUsdException(lastErrorMessage());
        }
        return new ComposedStage(h);
    }

    /// Open with payload load rules ("/A:all,/A/B:none,/C:only") and a population mask ("/A,/B").
    static ComposedStage openWithLoadRules(string path, string loadRules, string populationMask = "") {
        auto h = freeusd_composed_stage_open_ex_utf8(path.toStringz, loadRules.toStringz, populationMask.toStringz);
        if (h is null) {
            throw new FreeUsdException(lastErrorMessage());
        }
        return new ComposedStage(h);
    }

    /// Local transform at a time (16 numbers, row major); false when the prim is not on the stage.
    bool localTransform(string primPath, double time, ref double[16] m, out bool resets) {
        int r;
        const rc = freeusd_composed_stage_local_transform(handle, primPath.toStringz, time, m.ptr, &r);
        resets = r != 0;
        return rc == 0;
    }

    /// Local-to-world transform at a time; false when the prim is not on the stage.
    bool localToWorld(string primPath, double time, ref double[16] m) {
        return freeusd_composed_stage_local_to_world(handle, primPath.toStringz, time, m.ptr) == 0;
    }

    /// World-aligned bound: 1 with min/max set, 0 when empty, -1 if the prim is not on the stage.
    int worldBound(string primPath, double time, string purposes, ref double[3] min, ref double[3] max) {
        return freeusd_composed_stage_world_bound(handle, primPath.toStringz, time, purposes.toStringz, min.ptr, max.ptr);
    }

    /// Transforms, bounds, purpose and visibility of every prim as JSON.
    string geomJson(double time, string purposes = "") {
        return takeOwnedCString(freeusd_composed_stage_geom_json_utf8(handle, time, purposes.toStringz));
    }

    /// Material bound to a prim for a purpose ("allPurpose", "full", "preview"): 1 with material
    /// ("" when the binding targets no Material) and binding set, 0 when none applies, -1 if
    /// the prim is not on the stage.
    int boundMaterial(string primPath, string purpose, out string material, out string binding) {
        char* m;
        char* b;
        const r = freeusd_composed_stage_bound_material_utf8(handle, primPath.toStringz, purpose.toStringz, &m, &b);
        material = m is null ? "" : takeOwnedCString(m);
        binding = b is null ? "" : takeOwnedCString(b);
        return r;
    }

    /// Bound material and binding of every prim for each comma-separated purpose, as JSON.
    /// Attributes producing a shading input's or output's value, as a JSON array of paths.
    string valueProducingAttributesJson(string attrPath, bool shaderOutputsOnly = false) {
        return takeOwnedCString(freeusd_composed_stage_value_producing_attributes_json_utf8(handle, attrPath.toStringz,
            shaderOutputsOnly ? 1 : 0));
    }

    /// Shader and output name driving a Material terminal; false when there is none.
    bool materialSource(string materialPath, string terminal, string renderContext, out string shader, out string output) {
        char* s, o;
        const r = freeusd_composed_stage_material_source_utf8(handle, materialPath.toStringz, terminal.toStringz,
            renderContext.toStringz, &s, &o);
        if (r != 1) return false;
        shader = takeOwnedCString(s);
        output = takeOwnedCString(o);
        return true;
    }

    /// Coordinate system bindings that apply to a prim, as JSON [[name, binding, target], ...].
    string coordSysBindingsJson(string primPath) {
        return takeOwnedCString(freeusd_composed_stage_coord_sys_bindings_json_utf8(handle, primPath.toStringz));
    }

    /// Shading networks of the whole stage for comma-separated render contexts (",ri,mtlx"), as JSON.
    string shadeNetworkJson(string renderContexts = ",ri,mtlx") {
        return takeOwnedCString(freeusd_composed_stage_shade_network_json_utf8(handle, renderContexts.toStringz));
    }

    /// Whether the light reaches the prim (lightLink), or with shadow, casts shadows on it (shadowLink).
    bool lightLink(string lightPath, string primPath, bool shadow = false) {
        immutable r = freeusd_composed_stage_light_link_utf8(handle, lightPath.toStringz, primPath.toStringz, shadow ? 1 : 0);
        enforce(r >= 0, lastErrorMessage());
        return r == 1;
    }

    /// Sorted lights and light filters found from a prim, as a JSON array.
    string lightListJson(string primPath = "/", bool consultCache = false) {
        return takeOwnedCString(freeusd_composed_stage_light_list_json_utf8(handle, primPath.toStringz, consultCache ? 1 : 0));
    }

    /// Whether two PhysicsCollisionGroup prims may collide.
    bool isCollisionEnabled(string groupA, string groupB) {
        immutable r = freeusd_composed_stage_collision_enabled_utf8(handle, groupA.toStringz, groupB.toStringz);
        enforce(r >= 0, lastErrorMessage());
        return r == 1;
    }

    /// Light links, light lists and the collision group table as JSON.
    string luxPhysicsJson() {
        return takeOwnedCString(freeusd_composed_stage_lux_physics_json_utf8(handle));
    }

    /// Render spec of every RenderSettings prim as JSON; namespaces like "ri,arnold" pick the
    /// extra settings ("" for every namespaced attribute the schema does not define).
    string renderSettingsJson(string namespaces = "") {
        return takeOwnedCString(freeusd_composed_stage_render_settings_json_utf8(handle, namespaces.toStringz));
    }

    /// The root layer's renderSettingsPrimPath metadata ("" when unset).
    string renderSettingsPath() {
        return takeOwnedCString(freeusd_composed_stage_render_settings_path_utf8(handle));
    }

    string materialBindingsJson(string purposes = "allPurpose,full,preview") {
        return takeOwnedCString(freeusd_composed_stage_material_bindings_json_utf8(handle, purposes.toStringz));
    }

    /// Points, normals, extent and (rigid skinning) transform of a skinned prim as JSON; null if not skinned.
    string skinnedJson(string primPath, double time) {
        auto p = freeusd_composed_stage_skinned_json_utf8(handle, primPath.toStringz, time);
        return p is null ? null : takeOwnedCString(p);
    }

    /// Skinned points of a prim at a time as JSON "[[x,y,z],...]"; null when not skinned.
    string skinnedPointsJson(string primPath, double time) {
        auto p = freeusd_composed_stage_skinned_points_json_utf8(handle, primPath.toStringz, time);
        return p is null ? null : takeOwnedCString(p);
    }

    /// Skeleton poses and skinned points at comma-separated times ("0,1,2"), as JSON.
    string skelJson(string times) {
        return takeOwnedCString(freeusd_composed_stage_skel_json_utf8(handle, times.toStringz));
    }

    /// Load state of a prim: bit 1 loaded, bit 2 has a payload; -1 if not on the stage.
    int loadState(string primPath) {
        return freeusd_composed_stage_prim_load_state(handle, primPath.toStringz);
    }

    void close() {
        if (handle !is null) {
            freeusd_composed_stage_free(handle);
            handle = null;
        }
    }

    /// Stage snapshot as JSON: the cross-language contract text.
    string toJson() {
        return takeOwnedCString(freeusd_composed_stage_to_json_utf8(handle));
    }

    string[] errors() {
        string[] result;
        foreach (i; 0 .. freeusd_composed_stage_error_count(handle)) {
            result ~= takeOwnedCString(freeusd_composed_stage_error_utf8(handle, i));
        }
        return result;
    }

    string[] primPaths() {
        char** raw;
        size_t count;
        check(freeusd_composed_stage_prim_paths_utf8(handle, &raw, &count), "composed_stage_prim_paths");
        scope(exit) freeusd_path_list_free(raw, count);
        string[] result;
        foreach (i; 0 .. count) {
            result ~= fromStringz(raw[i]).idup;
        }
        return result;
    }

    /// 0 def, 1 over, 2 class, -1 when the prim is not on the stage.
    int specifier(string primPath) {
        return freeusd_composed_stage_specifier(handle, primPath.toStringz);
    }

    /// Attribute value at a stage time as JSON; null when it has no value then.
    string valueAtTimeJson(string attrPath, double time) {
        auto p = freeusd_composed_stage_value_at_time_json_utf8(handle, attrPath.toStringz, time);
        return p is null ? null : takeOwnedCString(p);
    }

    /// Like valueAtTimeJson, with variable expressions in asset values evaluated.
    string evaluatedValueAtTimeJson(string attrPath, double time) {
        auto p = freeusd_composed_stage_evaluated_value_at_time_json_utf8(handle, attrPath.toStringz, time);
        return p is null ? null : takeOwnedCString(p);
    }

    /// Snapshot with the schema fields per prim (same text as every other binding).
    string toSchemaJson() {
        return takeOwnedCString(freeusd_composed_stage_to_json_ex_utf8(handle, FREEUSD_COMPOSE_JSON_SCHEMA));
    }

    /// 1 when the prim's type is schemaName or derives from it, 0 when not, -1 when missing.
    int isA(string primPath, string schemaName) {
        return freeusd_composed_stage_is_a(handle, primPath.toStringz, schemaName.toStringz);
    }

    /// 1 when the API schema ("CollectionAPI" or "CollectionAPI:name") is applied, 0 when
    /// not, -1 when the prim is missing.
    int hasApi(string primPath, string apiName) {
        return freeusd_composed_stage_has_api(handle, primPath.toStringz, apiName.toStringz);
    }

    /// Paths a collection ("/Prim.collection:name") includes, sorted.
    string[] collectionPaths(string collectionPath) {
        return pathList(freeusd_composed_stage_collection_paths_json_utf8(handle, collectionPath.toStringz));
    }

    /// 1 when path is in the collection, 0 when not, -1 on error.
    int collectionIncludes(string collectionPath, string path) {
        return freeusd_composed_stage_collection_includes(handle, collectionPath.toStringz, path.toStringz);
    }

    /// Stage prims (and properties) a path expression matches, sorted.
    string[] matchPathExpression(string expression, string anchor = "/", bool includeProperties = false) {
        return pathList(freeusd_composed_stage_match_path_expression_json_utf8(handle, expression.toStringz,
            anchor.toStringz, includeProperties ? 1 : 0));
    }

    /// Like valueAtTimeJson, falling back to the schema's fallback value.
    string valueOrFallbackJson(string attrPath, double time) {
        auto p = freeusd_composed_stage_value_or_fallback_json_utf8(handle, attrPath.toStringz, time);
        return p is null ? null : takeOwnedCString(p);
    }
}

/// OpenUSD version the embedded schema data comes from (e.g. "26.11").
string schemaRegistryVersion() {
    return fromStringz(freeusd_schema_registry_version()).idup;
}

/// The whole schema registry as JSON.
string schemaRegistryJson() {
    return takeOwnedCString(freeusd_schema_registry_json_utf8());
}

/// Convert .usda/.usdc/.usdz input to .usda or .usdc output (chosen by extension).
void convertLayerFile(string inPath, string outPath, string crateVersion = "") {
    check(freeusd_layer_convert_file_with_crate_version_utf8(inPath.toStringz, outPath.toStringz,
        crateVersion.toStringz), "layer_convert_file");
}

/// Crate version of a .usdc file ("0.8.0"); null when it is not one.
string usdcFileVersion(string path) {
    auto p = freeusd_usdc_file_version_utf8(path.toStringz);
    return p is null ? null : takeOwnedCString(p);
}

/// Evaluate a variable expression against variables given as a USDA dictionary (may be empty).
/// Returns JSON {"value": ..., "errors": [...]}.
string evaluateVariableExpressionJson(string expression, string variablesUsda = "") {
    return takeOwnedCString(freeusd_evaluate_variable_expression_json_utf8(expression.toStringz, variablesUsda.toStringz));
}

/// Parse spline text (the "{ ... }" after ".spline =") for an attribute of type typeName and
/// evaluate it at times. JSON with the parsed spline and "values" (null where there is none).
string evaluateSplineJson(string typeName, string splineUsda, const(double)[] times) {
    return takeOwnedCString(freeusd_spline_evaluate_json_utf8(typeName.toStringz, splineUsda.toStringz,
        times.ptr, times.length));
}

/// True for package-relative paths ("outer[inner]").
bool isPackageRelativePath(string path) {
    return freeusd_ar_is_package_relative_path_utf8(path.toStringz) != 0;
}

/// Join a package path and a packaged path.
string joinPackageRelativePath(string packagePath, string packagedPath) {
    return takeOwnedCString(freeusd_ar_join_package_relative_path_utf8(packagePath.toStringz, packagedPath.toStringz));
}

/// Split at the outermost package, or the innermost when `innermost` is true.
string[2] splitPackageRelativePath(string path, bool innermost = false) {
    char* a;
    char* b;
    check(freeusd_ar_split_package_relative_path_utf8(path.toStringz, innermost ? 1 : 0, &a, &b),
        "split_package_relative_path");
    string[2] r = [takeOwnedCString(a), takeOwnedCString(b)];
    return r;
}

/// Anchor an asset path to a layer identifier (inside packages when needed).
string anchorAssetPath(string assetPath, string anchor) {
    return takeOwnedCString(freeusd_ar_anchor_asset_path_utf8(assetPath.toStringz, anchor.toStringz));
}

/// True when the file or (possibly nested) packaged file exists.
bool assetExists(string path) {
    return freeusd_ar_asset_exists_utf8(path.toStringz) != 0;
}

unittest {
    import std.file : readText;

    foreach (name; ["arcs", "relocate", "specifier", "order"]) {
        auto stage = ComposedStage.open("../../tests/fixtures/compose/" ~ name ~ "_root.usda");
        assert(stage.toJson() == readText("../../tests/fixtures/compose/" ~ name ~ "_root.expected.json"));
        assert(stage.errors().length == 0);
        stage.close();
    }
}

unittest {
    import std.algorithm.searching : canFind;
    import std.file : readText;

    auto stage = ComposedStage.open("../../tests/fixtures/compose/schema_root.usda");
    assert(stage.toSchemaJson() == readText("../../tests/fixtures/compose/schema_root.expected.json"));
    assert(stage.isA("/World/Ground", "Gprim") == 1);
    assert(stage.isA("/World/Group", "Xformable") == 0);
    assert(stage.isA("/Nope", "Typed") == -1);
    assert(stage.hasApi("/World/Ground", "CollectionAPI:lights") == 1);
    assert(stage.valueOrFallbackJson("/World/Ground.orientation", 0.0) == `"rightHanded"`);
    assert(schemaRegistryVersion() == "26.11");
    auto coll = ComposedStage.open("../../tests/fixtures/compose/collection_root.usda");
    assert(coll.collectionPaths("/World.collection:lights") == ["/World/Lights", "/World/Lights/Key"]);
    assert(coll.collectionIncludes("/World.collection:lights", "/World/Lights/Off") == 0);
    assert(coll.matchPathExpression("//{isa:Gprim}") == ["/World/Set/Floor"]);
    coll.close();
    assert(schemaRegistryJson().canFind(`"name":"Mesh"`));
    stage.close();
    assert(joinPackageRelativePath("a.usdz[b.usdz]", "c.usda") == "a.usdz[b.usdz[c.usda]]");
    assert(splitPackageRelativePath("a.usdz[b.usdz[c.usda]]", true) == ["a.usdz[b.usdz]", "c.usda"]);
    assert(splitPackageRelativePath("a.usdz[b.usdz[c.usda]]") == ["a.usdz", "b.usdz[c.usda]"]);
    assert(anchorAssetPath("../t.png", "/x/a.usdz[b.usdz[sub/c.usda]]") == "/x/a.usdz[b.usdz[t.png]]");
    assert(isPackageRelativePath("a.usdz[b]") && !isPackageRelativePath("a[b]c"));
    assert(evaluateVariableExpressionJson("`\"${A}/f\"`", "{ string A = \"x\" }") == `{"value":"x/f","errors":[]}`);
    assert(evaluateSplineJson("double", "{ 0: 0; post linear, 10: 10 }", [5.0, -1.0]) == `{"curveType":"bezier","preExtrapolation":"held","preSlope":0,"postExtrapolation":"held","postSlope":0,"innerLoop":null,"knots":[{"time":0,"value":0,"preValue":null,"interpolation":"linear","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"},{"time":10,"value":10,"preValue":null,"interpolation":"held","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"}],"values":[5,0]}`);
    auto sp = ComposedStage.open("../../tests/fixtures/compose/splines.usda");
    assert(sp.valueAtTimeJson("/P.a", 1.0) == "0.5");
    sp.close();
    auto ex = ComposedStage.open("../../tests/fixtures/compose/expr_root.usda");
    assert(ex.evaluatedValueAtTimeJson("/P.model", 0.0) == `"chair_high.usdc"`);
    assert(ex.valueAtTimeJson("/P.c", 0.0) == "1");
    ex.close();
    assert(assetExists("../../tests/fixtures/parity_package.usdz[textures/albedo.png]"));
    assert(!assetExists("../../tests/fixtures/parity_package.usdz[nope.png]"));
}

unittest {
    auto stage = ComposedStage.openWithLoadRules("../../tests/fixtures/compose/payload_root.usda", "/:none,/C/D:all", "/A,/C");
    assert(stage.loadState("/A") == 2);
    assert(stage.loadState("/C/D") == 3);
    assert(stage.loadState("/C/D/Kid") == 1);
    assert(stage.loadState("/B") == -1);
}

unittest {
    auto stage = ComposedStage.open("../../tests/fixtures/compose/geom.usda");
    double[3] lo, hi;
    assert(stage.worldBound("/W/C", 0, "", lo, hi) == 1);
    assert(lo == [-1.0, 0.0, 1.0] && hi == [3.0, 4.0, 5.0]);
    assert(stage.worldBound("/W/G", 0, "default", lo, hi) == 0);
    assert(stage.worldBound("/Nope", 0, "", lo, hi) == -1);
    double[16] m;
    bool resets;
    assert(stage.localTransform("/W/R", 0, m, resets) && resets && m[14] == -10);
    assert(stage.localToWorld("/W/C", 0, m) && m[12] == 1);
    assert(stage.geomJson(0).length > 0);
}

/// Writes opinions into a stage's layers with OpenUSD's authoring rules (docs/authoring.md).
final class StageEditor {
    private FreeusdStageEditor* handle;

    private this(FreeusdStageEditor* handle) {
        this.handle = handle;
    }

    ~this() {
        close();
    }

    /// Open a root layer for editing.
    static StageEditor open(string path) {
        auto h = freeusd_stage_editor_open_utf8(path.toStringz);
        if (h is null) {
            throw new FreeUsdException(lastErrorMessage());
        }
        return new StageEditor(h);
    }

    /// Start a new, empty root layer that save() writes to path.
    static StageEditor createNew(string path) {
        auto h = freeusd_stage_editor_create_new_utf8(path.toStringz);
        if (h is null) {
            throw new FreeUsdException(lastErrorMessage());
        }
        return new StageEditor(h);
    }

    /// Run one edit command, e.g. apply("define", "/World", "Xform").
    void apply(string[] words...) {
        const(char)*[] ptrs;
        foreach (w; words) {
            ptrs ~= w.toStringz;
        }
        if (freeusd_stage_editor_apply_utf8(handle, ptrs.ptr, ptrs.length) != 0) {
            throw new FreeUsdException(lastErrorMessage());
        }
    }

    /// A layer of the root layer stack as USDA text ("" for the root layer).
    string exportUsda(string layer = "") {
        return takeOwnedCString(freeusd_stage_editor_export_usda_utf8(handle, layer.toStringz));
    }

    /// Snapshot of the edited stage (same format as ComposedStage.toJson).
    string toJson() {
        return takeOwnedCString(freeusd_stage_editor_to_json_utf8(handle));
    }

    /// Write every edited layer to its file.
    void save() {
        if (freeusd_stage_editor_save(handle) != 0) {
            throw new FreeUsdException(lastErrorMessage());
        }
    }

    void close() {
        if (handle !is null) {
            freeusd_stage_editor_free(handle);
            handle = null;
        }
    }
}

unittest {
    import std.algorithm.searching : canFind;
    import std.file : tempDir, mkdirRecurse, rmdirRecurse;
    import std.path : buildPath;
    import std.process : thisProcessID;

    const dir = buildPath(tempDir, "freeusd_d_edit_" ~ thisProcessID.to!string);
    mkdirRecurse(dir);
    scope (exit) rmdirRecurse(dir);
    const root = buildPath(dir, "root.usda");
    auto ed = StageEditor.createNew(root);
    ed.apply("define", "/World/Box", "Cube");
    ed.apply("set", "/World/Box.size", "2");
    bool threw;
    try {
        ed.apply("arc", "/World", "references", "</A>", "9");
    } catch (FreeUsdException) {
        threw = true;
    }
    assert(threw);
    const text = ed.exportUsda();
    assert(text.canFind(`def Cube "Box"`) && text.canFind("double size = 2"));
    ed.save();
    auto stage = ComposedStage.open(root);
    assert(stage.toJson().canFind(`"/World/Box"`));
}

unittest {
    auto stage = ComposedStage.open("../../tests/fixtures/compose/material_binding.usda");
    string m, b;
    assert(stage.boundMaterial("/Root/A", "full", m, b) == 1);
    assert(m == "/Looks/M4" && b == "/Root.material:binding:collection:full:qq");
    assert(stage.boundMaterial("/Looks", "", m, b) == 0);
    assert(stage.boundMaterial("/Nope", "", m, b) == -1);
    assert(stage.materialBindingsJson().length > 0);
}

unittest {
    import std.algorithm.searching : canFind, startsWith;

    {
        auto net = ComposedStage.open("../../tests/fixtures/compose/shade_network.usda");
        assert(net.valueProducingAttributesJson("/Looks/Mat/NG/Surf.inputs:roughness") == `["/Looks/Mat.inputs:rough"]`);
        string shader, output;
        assert(net.materialSource("/Looks/Mat", "surface", "ri", shader, output) && shader == "/Looks/Mat/Ri" && output == "out");
        assert(!net.materialSource("/Looks/Mat", "volume", "", shader, output));
        assert(net.coordSysBindingsJson("/World/Child").startsWith(`[["uv:binding"`));
        assert(net.shadeNetworkJson().canFind(`"materials"`));
    }
    {
        import std.file : tempDir, remove;
        import std.path : buildPath;
        auto old = buildPath(tempDir, "freeusd_d_old.usdc");
        convertLayerFile("../../tests/fixtures/compose/lux.usda", old, "0.4.0");
        assert(usdcFileVersion(old) == "0.4.0");
        assert(usdcFileVersion("../../tests/fixtures/compose/lux.usda") is null);
        remove(old);
    }
    {
        auto render = ComposedStage.open("../../tests/fixtures/compose/render.usda");
        assert(render.renderSettingsPath() == "/Render/Settings");
        assert(render.renderSettingsJson("ri").canFind(`"ri:foo":"bar"`));
    }
    {
        auto lux = ComposedStage.open("../../tests/fixtures/compose/lux.usda");
        assert(!lux.lightLink("/World/Key", "/World/Set/Cup"));
        assert(lux.lightLink("/World/Key", "/World/Set/Table", true));
        assert(lux.lightListJson("/World", true) == `["/World/Set/Key"]`);
        assert(!lux.isCollisionEnabled("/Physics/Props", "/Physics/Floor"));
        assert(lux.luxPhysicsJson().canFind(`"collision"`));
    }
    auto stage = ComposedStage.open("../../tests/fixtures/compose/skel.usda");
    assert(stage.skinnedPointsJson("/R/D", 2).startsWith("[[0,0,1],[0.91421356"));
    assert(stage.skinnedPointsJson("/R/Skel", 0) is null);
    assert(stage.skinnedJson("/R/G/C", 2).canFind(`"transform":[`));
    assert(stage.skinnedJson("/R/Skel", 0) is null);
    assert(stage.skelJson("0,2").canFind(`"/R/Skel"`));
}

