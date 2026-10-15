#version 450
// Обводка существа под прицелом: ровный цвет (voxmodel_outline.vert).
layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = vColor;
}
