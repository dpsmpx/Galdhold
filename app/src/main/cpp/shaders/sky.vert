#version 450

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    // На дальней плоскости: при обратной глубине это z = 0 — небо видно
    // ровно там, где глубина осталась очищенной (GREATER_OR_EQUAL).
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
