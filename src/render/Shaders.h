#pragma once

namespace a360 {

// Fullscreen triangle vertex shader (no VBO needed)
inline constexpr const char* kAvataVertexShader = R"GLSL(
#version 330 core
out vec2 v_uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// Unified Avata 360 Kannala-Brandt 5-term Dual-Fisheye Stitch + Reframe Shader
// Supports:
//  - Dual-stream .OSV (u_sideBySide == 0) AND Side-by-Side .LRF (u_sideBySide == 1)
//  - Planar YUV420P/YUV420P10LE (u_semiPlanar == 0) AND Semi-Planar NV12/P010LE (u_semiPlanar == 1)
//  - Output Mode 0: Equirectangular 360° (for YouTube 4K/8K export & flat panorama preview)
//  - Output Mode 1: Virtual Camera Reframe (80°–180° FOV with UltraView / Rectilinear / Stereographic)
inline constexpr const char* kAvataFragmentShader = R"GLSL(
#version 330 core
in vec2 v_uv;
out vec4 fragColor;

uniform sampler2D u_y0, u_u0, u_v0;
uniform sampler2D u_y1, u_u1, u_v1;
uniform float u_valScale;     // 1.0 for 8-bit/P010-MSB, 64.0 for YUV420P10LE-LSB
uniform int u_sideBySide;     // 0 = dual textures (.OSV), 1 = side-by-side single texture (.LRF)
uniform int u_semiPlanar;     // 0 = 3-plane Y/U/V, 1 = 2-plane Y + RG(UV)
uniform int u_flipY;          // 0 = row 0 top (FBO export), 1 = row 0 bottom (Qt QOpenGLWidget)

uniform vec4 u_intr0;         // fx, fy, cx, cy in calibration sensor coords (3840x3840)
uniform vec4 u_intr1;
uniform float u_k0[5];
uniform float u_k1[5];
uniform vec2 u_calibDim;      // (3840, 3840)
uniform mat3 u_R0;            // body -> top lens camera frame
uniform mat3 u_R1;            // body -> bottom lens camera frame
uniform mat3 u_Rstab;         // world -> body stabilization matrix

uniform int u_renderMode;     // 0 = Equirectangular 360, 1 = Virtual Camera Reframe
uniform mat3 u_Rview;         // camera-local -> world rotation (Yaw/Pitch/Roll)
uniform float u_fovDeg;       // Horizontal FOV in degrees [80, 180]
uniform float u_aspect;       // Output width / height
uniform int u_projMode;       // 0 = UltraView Auto, 1 = Rectilinear, 2 = Stereographic
uniform float u_blendDeg;     // Half-width of equator feathering band (deg), default 3.5

const float PI = 3.14159265358979323846;

vec3 yuvToRgbBT709(float Y, float U, float V) {
    float y = (Y - 16.0 / 255.0) * (255.0 / 219.0);
    float u = (U - 128.0 / 255.0) * (255.0 / 224.0);
    float v = (V - 128.0 / 255.0) * (255.0 / 224.0);
    float r = y + 1.5748 * v;
    float g = y - 0.187324 * u - 0.468124 * v;
    float b = y + 1.8556 * u;
    return clamp(vec3(r, g, b), 0.0, 1.0);
}

vec3 sampleLens(int idx, vec2 px) {
    vec2 uv = (px + 0.5) / u_calibDim;
    if (u_sideBySide == 1) {
        // Left half [0, 0.5] = top lens (0), right half [0.5, 1.0] = bottom lens (1)
        float ux = clamp(uv.x, 0.001, 0.999) * 0.5 + (idx == 1 ? 0.5 : 0.0);
        vec2 suv = vec2(ux, clamp(uv.y, 0.001, 0.999));
        float Y = texture(u_y0, suv).r * u_valScale;
        float U, V;
        if (u_semiPlanar == 1) {
            vec2 c = texture(u_u0, suv).rg * u_valScale;
            U = c.x; V = c.y;
        } else {
            U = texture(u_u0, suv).r * u_valScale;
            V = texture(u_v0, suv).r * u_valScale;
        }
        return yuvToRgbBT709(Y, U, V);
    } else {
        float Y, U, V;
        if (idx == 0) {
            Y = texture(u_y0, uv).r * u_valScale;
            if (u_semiPlanar == 1) {
                vec2 c = texture(u_u0, uv).rg * u_valScale;
                U = c.x; V = c.y;
            } else {
                U = texture(u_u0, uv).r * u_valScale;
                V = texture(u_v0, uv).r * u_valScale;
            }
        } else {
            Y = texture(u_y1, uv).r * u_valScale;
            if (u_semiPlanar == 1) {
                vec2 c = texture(u_u1, uv).rg * u_valScale;
                U = c.x; V = c.y;
            } else {
                U = texture(u_u1, uv).r * u_valScale;
                V = texture(u_v1, uv).r * u_valScale;
            }
        }
        return yuvToRgbBT709(Y, U, V);
    }
}

bool projectKB5(vec3 p, vec4 intr, float k[5], out vec2 px, out float theta) {
    float rxy = length(p.xy);
    theta = atan(rxy, p.z);
    if (theta > 1.76) return false;
    float t2 = theta * theta;
    float td = theta * (1.0 + t2 * (k[0] + t2 * (k[1] + t2 * (k[2] + t2 * (k[3] + t2 * k[4])))));
    float sc = (rxy > 1e-6) ? (td / rxy) : 1.0;
    px = intr.xy * (p.xy * sc) + intr.zw;
    return (px.x >= 0.0 && px.x < u_calibDim.x - 1.0 &&
            px.y >= 0.0 && px.y < u_calibDim.y - 1.0);
}

vec3 computeWorldRay(vec2 uv) {
    if (u_renderMode == 0) {
        // Equirectangular 360: uv.y=0 -> zenith (+Z), uv.y=1 -> nadir (-Z)
        float az = (uv.x - 0.5) * 2.0 * PI;
        float el = (0.5 - uv.y) * PI;
        float ce = cos(el), se = sin(el);
        return vec3(ce * cos(az), -ce * sin(az), se);
    } else {
        // Virtual Camera Reframe (80°–180° FOV)
        // Screen coords: x in [-1, 1] (left to right), y in [-1/aspect, 1/aspect] (bottom to top)
        float x = uv.x * 2.0 - 1.0;
        float y = (1.0 - uv.y * 2.0) / max(0.01, u_aspect);

        float fov = clamp(u_fovDeg, 30.0, 180.0);
        float halfRad = radians(fov * 0.5);

        // Unified Generalized Stereographic parameter m in (0, 1]:
        //  m = 1.0 -> exact rectilinear pinhole
        //  m = 0.5 -> exact conformal stereographic (handles 180°+ smoothly!)
        float m = 1.0;
        if (u_projMode == 0) {
            // UltraView Auto: natural rectilinear at <=85°, glides smoothly to stereographic by 145°+
            m = mix(1.0, 0.48, smoothstep(85.0, 145.0, fov));
        } else if (u_projMode == 1) {
            // Rectilinear (clamp safe m near 180° to avoid infinity)
            halfRad = min(halfRad, radians(68.0)); // max ~136° pure rectilinear
            m = 1.0;
        } else {
            // Stereographic / Little Planet
            m = 0.5;
        }

        float S = tan(m * halfRad) / m;
        vec2 p = vec2(x, y);
        float plen = length(p);
        vec3 dLocal;
        if (plen < 1e-6) {
            dLocal = vec3(1.0, 0.0, 0.0);
        } else {
            float r = plen * S;
            float theta = atan(m * r) / m;
            vec2 dir2 = p / plen;
            // Local camera frame: +X = forward, -Y = right, +Z = up
            dLocal = vec3(cos(theta), -sin(theta) * dir2.x, sin(theta) * dir2.y);
        }
        return normalize(u_Rview * dLocal);
    }
}

void main() {
    vec2 uv = vec2(v_uv.x, (u_flipY == 1) ? (1.0 - v_uv.y) : v_uv.y);
    vec3 dw = computeWorldRay(uv);
    vec3 db = u_Rstab * dw;
    vec3 d0 = u_R0 * db;
    vec3 d1 = u_R1 * db;

    vec2 px0, px1;
    float th0, th1;
    bool ok0 = projectKB5(d0, u_intr0, u_k0, px0, th0);
    bool ok1 = projectKB5(d1, u_intr1, u_k1, px1, th1);

    vec3 col = vec3(0.0);
    float hb = radians(max(0.5, u_blendDeg));
    if (ok0 && ok1) {
        float diff = (th1 - th0) * 0.5;
        float t = clamp(diff / (2.0 * hb) + 0.5, 0.0, 1.0);
        float w0 = t * t * (3.0 - 2.0 * t);
        vec3 c0 = sampleLens(0, px0);
        vec3 c1 = sampleLens(1, px1);
        col = mix(c1, c0, w0);
    } else if (ok0) {
        col = sampleLens(0, px0);
    } else if (ok1) {
        col = sampleLens(1, px1);
    }
    fragColor = vec4(col, 1.0);
}
)GLSL";

} // namespace a360
