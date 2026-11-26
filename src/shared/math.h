#pragma once

#include <cmath>

namespace vp {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
};

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    Vec3() = default;
    Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }

    double length() const { return std::sqrt(x * x + y * y + z * z); }
    Vec3 normalized() const {
        const double len = length();
        return len > 1e-9 ? Vec3{x / len, y / len, z / len} : Vec3{};
    }
};

inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Column-major 4x4 matrix, matching what OpenGL expects from glUniformMatrix4fv.
struct Mat4 {
    float m[16]{};
};

Mat4 mat4Identity();
Mat4 mat4Multiply(const Mat4& a, const Mat4& b);
Mat4 mat4Perspective(float fovYRadians, float aspect, float nearPlane, float farPlane);
Mat4 mat4LookAt(const Vec3& eye, const Vec3& center, const Vec3& up);
Mat4 mat4Translate(const Vec3& t);

// Minecraft-compatible view direction for an entity/camera rotation.
// yaw 0 looks toward +Z, yaw 90 toward -X, positive pitch looks down.
Vec3 viewDirection(float yawDegrees, float pitchDegrees);

// Projects a world position through view*projection. Returns false when the point
// is behind the camera. `depth` is the NDC z value in [0,1] for occlusion tests.
bool projectPoint(const Mat4& viewProjection, const Vec3& world, float screenWidth, float screenHeight, Vec2& out,
                  float& depth);

} // namespace vp
