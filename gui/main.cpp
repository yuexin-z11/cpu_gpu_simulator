// socsim-gui: runs a program with event recording and replays it in a window (on the
// desktop through GLFW and OpenGL, or in a browser through Emscripten and WebGL 2)

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <implot.h>

#include "panels.hpp"
#include "replay.hpp"
#include "socsim/config.hpp"

namespace {
// the few OpenGL calls made here, loaded through GLFW so libGL is never linked
struct Gl {
    void (*viewport)(int, int, int, int)                                       = nullptr;
    void (*clear_color)(float, float, float, float)                            = nullptr;
    void (*clear)(unsigned int)                                                = nullptr;
    void (*pixel_store)(unsigned int, int)                                     = nullptr;
    void (*read_pixels)(int, int, int, int, unsigned int, unsigned int, void*) = nullptr;
};
constexpr unsigned int kColorBufferBit = 0x00004000;
constexpr unsigned int kPackAlignment  = 0x0D05;
constexpr unsigned int kRgb            = 0x1907;
constexpr unsigned int kUnsignedByte   = 0x1401;

template <typename F>
void load_gl(F& fn, const char* name) {
    fn = reinterpret_cast<F>(glfwGetProcAddress(name));
}

// fills `gl`: from GLFW on the desktop, straight from WebGL in the browser
void load_all(Gl& gl) {
#ifdef __EMSCRIPTEN__
    gl.viewport    = glViewport;
    gl.clear_color = glClearColor;
    gl.clear       = glClear;
    gl.pixel_store = glPixelStorei;
    gl.read_pixels = glReadPixels;
#else
    load_gl(gl.viewport, "glViewport");
    load_gl(gl.clear_color, "glClearColor");
    load_gl(gl.clear, "glClear");
    load_gl(gl.pixel_store, "glPixelStorei");
    load_gl(gl.read_pixels, "glReadPixels");
#endif
}

// writes the current framebuffer to `path` as a binary PPM image (rows flipped top-down)
bool save_ppm(const Gl& gl, int width, int height, const std::string& path) {
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 3);
    gl.pixel_store(kPackAlignment, 1);
    gl.read_pixels(0, 0, width, height, kRgb, kUnsignedByte, pixels.data());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", width, height);
    // OpenGL's first row is the bottom of the image
    for (int y = height - 1; y >= 0; --y)
        std::fwrite(pixels.data() + static_cast<std::size_t>(y) * width * 3, 1,
                    static_cast<std::size_t>(width) * 3, f);
    std::fclose(f);
    return true;
}

// the ELF files in programs/bin, sorted by name
std::vector<std::string> find_programs() {
    std::vector<std::string> out;
    const std::filesystem::path dir = std::filesystem::path(SOCSIM_SOURCE_DIR) / "programs" / "bin";
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
        if (entry.path().extension() == ".elf") out.push_back(entry.path().string());
    std::sort(out.begin(), out.end());
    return out;
}

// everything one frame needs, so the browser can call frame() on its own schedule
struct App {
    GLFWwindow* window = nullptr;
    Gl gl;
    gui::UiState ui;
    gui::Replay replay;
    std::string screenshot;
    int frames  = 0;
    double last = 0.0;
};

// draws one frame; with --screenshot, saves the 5th frame and asks the window to close
void frame(App& app) {
    glfwPollEvents();
#ifdef __EMSCRIPTEN__
    // follow the browser window, so the fixed layout always fills the page
    // the canvas is styled to fill the page, so its CSS size is the page size
    double css_w = 0.0, css_h = 0.0;
    emscripten_get_element_css_size("#canvas", &css_w, &css_h);
    const int page_w = static_cast<int>(css_w);
    const int page_h = static_cast<int>(css_h);
    int win_w = 0, win_h = 0;
    glfwGetWindowSize(app.window, &win_w, &win_h);
    if (page_w != win_w || page_h != win_h) glfwSetWindowSize(app.window, page_w, page_h);
#endif
    const double now = glfwGetTime();
    app.replay.advance(now - app.last);
    app.last = now;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    gui::draw_controls(app.ui, app.replay);
    gui::draw_timeline(app.ui, app.replay);
    gui::draw_warp_lanes(app.ui, app.replay);
    gui::draw_cache(app.ui, app.replay);
    gui::draw_stats(app.ui, app.replay);
    gui::draw_help(app.ui);
    ImGui::Render();

    int width = 0, height = 0;
    glfwGetFramebufferSize(app.window, &width, &height);
    app.gl.viewport(0, 0, width, height);
    app.gl.clear_color(0.07f, 0.08f, 0.11f, 1.0f);
    app.gl.clear(kColorBufferBit);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    if (!app.screenshot.empty() && ++app.frames == 5) {
        const bool ok = save_ppm(app.gl, width, height, app.screenshot);
        std::fprintf(ok ? stdout : stderr, "%s %s\n", ok ? "saved" : "error: could not write",
                     app.screenshot.c_str());
        glfwSetWindowShouldClose(app.window, GLFW_TRUE);
    }
    glfwSwapBuffers(app.window);
}

void usage() {
    std::fprintf(stderr,
                 "usage: socsim-gui [--config <chip.json>] [--program <prog.elf>]\n"
                 "                  [--cursor <cycle>] [--screenshot <out.ppm>] [--intro]\n");
}
}  // namespace

int main(int argc, char** argv) {
    // static: the browser keeps calling frame() after main returns
    static App app;
    gui::UiState& ui        = app.ui;
    gui::Replay& replay     = app.replay;
    std::string& screenshot = app.screenshot;
    ui.programs             = find_programs();
    std::string config_path = SOCSIM_SOURCE_DIR "/configs/default.json";
    std::string program;
    long long start_cursor = -1;
    // the welcome popup opens at start-up, except for screenshots unless --intro asks for it
    bool intro = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--intro") == 0) {
            intro = true;
            continue;
        }
        // every other option takes one value
        if (i + 1 >= argc) {
            usage();
            return 2;
        }
        if (std::strcmp(argv[i], "--program") == 0) {
            program = argv[++i];
        } else if (std::strcmp(argv[i], "--config") == 0) {
            config_path = argv[++i];
        } else if (std::strcmp(argv[i], "--cursor") == 0) {
            start_cursor = std::atoll(argv[++i]);
        } else if (std::strcmp(argv[i], "--screenshot") == 0) {
            screenshot = argv[++i];
        } else {
            usage();
            return 2;
        }
    }

    try {
        ui.config = socsim::load_config(config_path);
        // a --program on the command line is selected and run straight away
        if (!program.empty()) {
            const auto it    = std::find(ui.programs.begin(), ui.programs.end(), program);
            ui.program_index = static_cast<int>(it - ui.programs.begin());
            if (it == ui.programs.end()) ui.programs.push_back(program);
            replay.load(ui.config, program);
            if (start_cursor >= 0) replay.seek(static_cast<socsim::Cycle>(start_cursor));
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "error: glfwInit failed (is DISPLAY set?)\n");
        return 1;
    }
#ifdef __EMSCRIPTEN__
    // WebGL 2 = OpenGL ES 3.0
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#else
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#endif
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    GLFWwindow* window = glfwCreateWindow(1440, 900, "SoCSim replay", nullptr, nullptr);
    app.window         = window;
    if (!window) {
        std::fprintf(stderr, "error: could not create an OpenGL 3.3 window\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    load_all(app.gl);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();
    // keep the layout fixed; do not write imgui.ini next to the program
    ImGui::GetIO().IniFilename = nullptr;
    // larger text and spacing on high-DPI screens
    float xscale = 1.0f, yscale = 1.0f;
    glfwGetWindowContentScale(window, &xscale, &yscale);
    const float scale = std::max(1.0f, xscale);
    ui.fonts          = gui::load_fonts(scale);
    gui::apply_theme(scale);
    ui.show_help = screenshot.empty() || intro;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
#ifdef __EMSCRIPTEN__
    // mouse wheel and resize events come from the page's canvas
    ImGui_ImplGlfw_InstallEmscriptenCallbacks(window, "#canvas");
    ImGui_ImplOpenGL3_Init("#version 300 es");
    app.last = glfwGetTime();
    // the browser calls frame() once per display refresh; main never returns from here
    emscripten_set_main_loop_arg([](void* a) { frame(*static_cast<App*>(a)); }, &app, 0, true);
    return 0;
#else
    ImGui_ImplOpenGL3_Init("#version 330");

    // with --screenshot, a few frames are drawn so the layout settles, then one is saved
    app.last = glfwGetTime();
    while (!glfwWindowShouldClose(window))
        frame(app);
#endif

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
