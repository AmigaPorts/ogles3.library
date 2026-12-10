/* SPDX-License-Identifier: MIT */
#include <graphics/displayinfo.h>
#include <proto/exec.h>
#include <proto/ogles3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char vertex_shader[] =
    "#version 300 es\nlayout(location=2) in vec2 position;\nout vec2 uv;\n"
    "void main() { gl_Position = vec4(position, 0.0, 1.0); uv = position * 0.5 + 0.5; }\n";
static const char fragment_shader[] =
    "#version 300 es\nprecision mediump float;\nin vec2 uv;\n"
    "uniform sampler2D image;\nuniform vec4 paint;\nout vec4 color;\n"
    "void main() { color = texture(image, uv) * paint; }\n";

static GLuint compileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[256];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        printf("Compile log: %s\n", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static BOOL matches(GLint x, GLint y, const GLubyte expected[3])
{
    GLubyte color[4] = {0, 0, 0, 0};
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, color);
    printf("Pixel %ld,%ld = %u,%u,%u,%u\n", x, y, color[0], color[1], color[2], color[3]);
    for (unsigned component = 0; component < 3; ++component) {
        if (abs((int)color[component] - expected[component]) > 5) {
            return FALSE;
        }
    }
    return TRUE;
}

static BOOL rejectsInvalidShader(void)
{
    const char *invalid = "#version 300 es\nvoid main() { gl_Position = missing_stage_symbol; }\n";
    GLuint shader = glCreateShader(GL_VERTEX_SHADER);
    if (!shader) {
        return FALSE;
    }

    glShaderSource(shader, 1, &invalid, NULL);
    glCompileShader(shader);
    GLint compiled = 0;
    char log[256];
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    glGetShaderInfoLog(shader, sizeof(log), NULL, log);
    glDeleteShader(shader);

    printf("RTG3D invalid shader compile status %ld. Diagnostic %s\n", compiled, log);
    return compiled == GL_FALSE && strstr(log, "missing_stage_symbol") && glGetError() == GL_NO_ERROR;
}

int main(int argc, char **argv)
{
    if (argc != 2 || !OGLES3Open()) {
        puts("Usage: RTGGLES3Pixels <Picasso96 mode ID in hexadecimal>");
        return 20;
    }

    char *end;
    ULONG mode = strtoul(argv[1], &end, 16);
    if (!mode || mode == INVALID_ID || *end) {
        puts("Invalid mode ID");
        OGLES3Close();
        return 20;
    }

    ULONG error = 99, width = 0, height = 0;
    void *context = aglCreateContextTags2(&error, OGLES3_CCT_MODEID, mode, OGLES3_CCT_DEPTH, 16,
        OGLES3_CCT_PISTORM_ES_VERSION, 30, OGLES3_CCT_GET_WIDTH, (ULONG)&width,
        OGLES3_CCT_GET_HEIGHT, (ULONG)&height, OGLES3_CCT_VSYNC, FALSE, TAG_DONE);
    if (!context) {
        printf("Context error %lu\n", error);
        OGLES3Close();
        return 20;
    }

    BOOL ok = FALSE;
    aglMakeCurrent(context);
    const GLubyte *renderer = glGetString(GL_RENDERER);
    if (!renderer || strcmp((const char *)renderer, "Picasso96 RTG3D")) {
        puts("Shared provider was not selected");
        goto done;
    }
    if (!rejectsInvalidShader()) {
        goto done;
    }

    GLuint vertex = compileShader(GL_VERTEX_SHADER, vertex_shader);
    GLuint fragment = compileShader(GL_FRAGMENT_SHADER, fragment_shader);
    if (!vertex || !fragment) {
        goto done;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);

    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[256];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        printf("Link log: %s\n", log);
        goto done;
    }

    const GLfloat vertices[] = {-1, -1, 1, -1, 0, 1};
    const GLushort elements[] = {0, 1, 2};
    const GLubyte pixels[] = {255, 128, 0, 255, 255, 128, 0, 255,
                              255, 128, 0, 255, 255, 128, 0, 255};
    GLuint buffers[2], texture;

    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "image"), 0);
    glUniform4f(glGetUniformLocation(program, "paint"), 1, 1, 1, 1);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    glGenBuffers(2, buffers);
    glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    glEnableVertexAttribArray(2);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(elements), elements, GL_STATIC_DRAW);

    glEnable(GL_DEPTH_TEST);
    glClearColor(0, 0, 1, 1);
    glClearDepthf(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, NULL);

    static const GLubyte triangle[3] = {255, 128, 0};
    static const GLubyte background[3] = {0, 0, 255};
    puts("Before first swap");
    ok = matches(width / 2, height / 3, triangle);
    ok = matches(width / 8, height * 7 / 8, background) && ok;

    aglSwapBuffers();
    glFinish();
    puts("After swap");
    ok = matches(width / 2, height / 3, triangle) && ok;
    ok = matches(width / 8, height * 7 / 8, background) && ok;
    GLenum gl_error = glGetError();
    printf("RTG3D ES300 textured indexed triangle, %lux%lu, GL error %04lx\n", width, height, gl_error);
    ok = gl_error == GL_NO_ERROR && ok;

done:
    aglDestroyContext(context);
    OGLES3Close();
    puts(ok ? "PASS GLES3 RTG3D hardware pixels" : "FAIL GLES3 RTG3D hardware pixels");
    return ok ? 0 : 20;
}
