#include "shared/math.h"

namespace vp {

Mat4 mat4Identity() {
    Mat4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

Mat4 mat4Multiply(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[c * 4 + k];
            }
            r.m[c * 4 + row] = sum;
        }
    }
    return r;
}

Mat4 mat4Perspective(float fovYRadians, float aspect, float nearPlane, float farPlane) {
    Mat4 r{};
    const float f = 1.0f / std::tan(fovYRadians * 0.5f);
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (farPlane + nearPlane) / (nearPlane - farPlane);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * farPlane * nearPlane) / (nearPlane - farPlane);
    return r;
}

Mat4 mat4LookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
    const Vec3 f = (center - eye).normalized();
    const Vec3 s = cross(f, up).normalized();
    const Vec3 u = cross(s, f);

    Mat4 r = mat4Identity();
    r.m[0] = static_cast<float>(s.x);
    r.m[4] = static_cast<float>(s.y);
    r.m[8] = static_cast<float>(s.z);
    r.m[12] = static_cast<float>(-dot(s, eye));

    r.m[1] = static_cast<float>(u.x);
    r.m[5] = static_cast<float>(u.y);
    r.m[9] = static_cast<float>(u.z);
    r.m[13] = static_cast<float>(-dot(u, eye));

    r.m[2] = static_cast<float>(-f.x);
    r.m[6] = static_cast<float>(-f.y);
    r.m[10] = static_cast<float>(-f.z);
    r.m[14] = static_cast<float>(dot(f, eye));
    return r;
}

Mat4 mat4Translate(const Vec3& t) {
    Mat4 r = mat4Identity();
    r.m[12] = static_cast<float>(t.x);
    r.m[13] = static_cast<float>(t.y);
    r.m[14] = static_cast<float>(t.z);
    return r;
}

Vec3 viewDirection(float yawDegrees, float pitchDegrees) {
    const double yaw = yawDegrees * 3.14159265358979323846 / 180.0;
    const double pitch = pitchDegrees * 3.14159265358979323846 / 180.0;
    const double cosPitch = std::cos(pitch);
    return {-std::sin(yaw) * cosPitch, -std::sin(pitch), std::cos(yaw) * cosPitch};
}

bool projectPoint(const Mat4& vp, const Vec3& world, float screenWidth, float screenHeight, Vec2& out,
                  float& depth) {
    const float x = static_cast<float>(world.x);
    const float y = static_cast<float>(world.y);
    const float z = static_cast<float>(world.z);

    const float cx = vp.m[0] * x + vp.m[4] * y + vp.m[8] * z + vp.m[12];
    const float cy = vp.m[1] * x + vp.m[5] * y + vp.m[9] * z + vp.m[13];
    const float cz = vp.m[2] * x + vp.m[6] * y + vp.m[10] * z + vp.m[14];
    const float cw = vp.m[3] * x + vp.m[7] * y + vp.m[11] * z + vp.m[15];

    if (cw <= 0.0001f) {
        return false;
    }

    const float ndcX = cx / cw;
    const float ndcY = cy / cw;
    const float ndcZ = cz / cw;

    out.x = (ndcX * 0.5f + 0.5f) * screenWidth;
    out.y = (0.5f - ndcY * 0.5f) * screenHeight;
    depth = ndcZ;
    return true;
}

} // namespace vp
