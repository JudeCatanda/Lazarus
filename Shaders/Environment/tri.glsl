@header #include <glm/glm.hpp>
@ctype mat4 glm::mat4

@vs vs
in vec3 position;
in vec3 normal;

out vec3 v_normal;

layout (binding=0) uniform vs_params {
    mat4 proj;
    mat4 view;
};

void main() {
    gl_Position = proj * view * vec4(position * 1.3, 1.0);
    v_normal = normal;
}
@end

@fs fs
in vec3 v_normal;
out vec4 frag_color;

void main() {
    float light = max(dot(normalize(v_normal), normalize(vec3(0.5, 1.0, 0.8))), 0.0);
    frag_color = vec4(vec3(0.2 + 0.8 * light), 1.0);
}
@end

@program triangle vs fs
