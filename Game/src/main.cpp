#include <sokol_gfx.h>
#include <sokol_log.h>
#include <sokol_glue.h>
#define SOKOL_GFX_INCLUDED
#include "Environment/tri.h";

#include <GLFW/glfw3.h>
#include <cstddef>

#include "ModelLoader.hpp"

#include <glm/glm.hpp>
#include <glm/ext.hpp>

#include <iostream>

sg_pixel_format color = SG_PIXELFORMAT_RGBA8;
sg_pixel_format depth = SG_PIXELFORMAT_DEPTH_STENCIL;
int sample = 1;
int fbuffer = 0;

struct globals {
    sg_pipeline pipe;
    sg_bindings bind;
    sg_pass_action action;
} _g;

glm::vec3 pos(0.0f, 0.5f, 3.0f);
glm::vec3 front(0.0f, 0.0f, -1.0f);
glm::vec3 up(0.0, 1.0f, 0.0f);
vs_params_t params = {};

void key_call(GLFWwindow *window, float delta);

bool first_m = true;
float last_x = 800.0f/2.0f;
float last_y = 600.0f/2.0f;
float pitch = 0.0f;
float yaw = -90.0f;
void mouse_moved(GLFWwindow* window, double in_x, double in_y);

float deltaTime = 0.0f;	// time between current frame and last frame
float lastFrame = 0.0f;

int main() {
    if (!glfwInit()) return -1;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_DEPTH_BITS, 24);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);

    GLFWwindow* window = glfwCreateWindow(800, 600, "Lazarus @ Debug", nullptr, nullptr);
    if (!window) return -1;
    glfwMakeContextCurrent(window);
    glfwSetCursorPosCallback(window, mouse_moved);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    sg_desc desc = {};
    desc.environment.defaults.color_format = color;
    desc.environment.defaults.depth_format = depth;
    desc.environment.defaults.sample_count = sample;
    desc.logger.func = slog_func;
    sg_setup(&desc);

    // --- model ---
    ModelLoader house("House.glb");
    if (!house.Ok()) {
        sg_shutdown();
        glfwTerminate();
        return -1;
    }

    sg_buffer_desc vb = {};
    vb.data = { house.Vertices().data(), house.VertexBytes() };
    _g.bind.vertex_buffers[0] = sg_make_buffer(&vb);

    sg_buffer_desc ib = {};
    ib.usage.index_buffer = true;
    ib.data = { house.Indices().data(), house.IndexBytes() };
    _g.bind.index_buffer = sg_make_buffer(&ib);

    // --- pipeline ---
    sg_shader shader = sg_make_shader(triangle_shader_desc(sg_query_backend()));

    sg_pipeline_desc pipe_desc = {};
    pipe_desc.shader = shader;
    pipe_desc.layout.buffers[0].stride = sizeof(Vertex); // buffer is 32 bytes/vertex, not 12
    pipe_desc.layout.attrs[ATTR_triangle_position].format = SG_VERTEXFORMAT_FLOAT3;
    pipe_desc.layout.attrs[ATTR_triangle_position].offset = offsetof(Vertex, pos);
    pipe_desc.index_type = SG_INDEXTYPE_UINT32;
    pipe_desc.face_winding = SG_FACEWINDING_CCW; // glTF is CCW
    pipe_desc.cull_mode = SG_CULLMODE_NONE;      // debug; switch to BACK later
    pipe_desc.depth.pixel_format = depth;
    pipe_desc.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    pipe_desc.depth.write_enabled = true;
    _g.pipe = sg_make_pipeline(&pipe_desc);

    _g.action.colors[0].load_action = SG_LOADACTION_CLEAR;
    _g.action.colors[0].clear_value = { 0.4706f, 0.6549f, 1.0f, 1.0f };
    _g.action.depth.load_action = SG_LOADACTION_CLEAR;
    _g.action.depth.clear_value = 1.0f;

    int w, h;
    glfwGetFramebufferSize(window, &w, &h);

    glm::mat4 view(1.0f);
    glm::mat4 perspective = glm::perspective((float)glm::radians(80.0f), ((float)w/(float)h), 0.1f, 1000.0f);



    view = glm::lookAt(pos, pos+front, up);


    params.proj = perspective;
    params.view = view;

    float speed = 0.2f;

    // --- loop ---
    while (!glfwWindowShouldClose(window)) {
        float currentFrame = static_cast<float>(glfwGetTime());
        deltaTime = currentFrame - lastFrame;
        lastFrame = currentFrame;

        glfwPollEvents();
        key_call(window, deltaTime);
        view = glm::lookAt(pos, pos+front, up);

        glfwGetFramebufferSize(window, &w, &h);

        sg_pass pass = {};
        pass.action = _g.action;
        pass.swapchain.depth_format = depth;
        pass.swapchain.color_format = color;
        pass.swapchain.sample_count = sample;
        pass.swapchain.gl.framebuffer = fbuffer;
        pass.swapchain.width = w;
        pass.swapchain.height = h;

        sg_begin_pass(&pass);
        sg_apply_pipeline(_g.pipe);
        sg_apply_bindings(_g.bind);

        params.proj = perspective;
        params.view = view;
        sg_apply_uniforms(UB_vs_params, SG_RANGE(params));

        for (const SubMesh& s : house.SubMeshes())
            sg_draw(s.firstIndex, s.indexCount, 1);
        sg_end_pass();
        sg_commit();

        glfwSwapBuffers(window);
    }

    sg_shutdown();
    glfwTerminate();
    return 0;
}


void key_call(GLFWwindow *window, float delta) {
    float speed_cam = 20.0f*delta;
    if(glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) {
        pos -= speed_cam * front;
    }
    if(glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) {
        pos += speed_cam * front;
    }
    if(glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) {
        pos -= glm::normalize(glm::cross(front, up)) * speed_cam;
    }
    if(glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) {
        pos += glm::normalize(glm::cross(front, up)) * speed_cam;
    }
};

void mouse_moved(GLFWwindow* window, double in_x, double in_y) {
    float x = (float)in_x;
    float y = (float)in_y;

    if(first_m) {
        last_x = x;
        last_y = y;
        first_m = false;
    }

    //std::cout << (float)x << ", " << (float)y << "\n";
    float offset_x = x - last_x;
    float offset_y = last_y - y;
    //std::cout << "OFFSET\n";
    //std::cout << "x: " << offset_x << ", ";
    //std::cout << "y: " << offset_y << "\n";
    last_x = x;
    last_y = y;

    float sens = 0.1f;
    offset_x *= sens;
    offset_y *= sens;

    yaw += offset_x;
    pitch += offset_y;

    front.x = glm::cos(glm::radians(yaw)) * glm::cos(glm::radians(pitch));
    front.y = glm::sin(glm::radians(pitch));
    front.z = glm::sin(glm::radians(yaw)) * glm::cos(glm::radians(pitch));
    front = glm::normalize(front);
};
