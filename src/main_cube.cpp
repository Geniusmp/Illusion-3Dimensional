#include <iostream>
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

// Window dimensions
const unsigned int WIDTH = 1000;
const unsigned int HEIGHT = 700;

// Vertex shader
const char* vertexShaderSource = R"(
#version 330 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aColor;

out vec3 ourColor;

uniform mat4 MVP;

void main()
{
    gl_Position = MVP * vec4(aPos, 1.0);
    ourColor = aColor;
}
)";

// Fragment shader
const char* fragmentShaderSource = R"(
#version 330 core

in vec3 ourColor;
out vec4 FragColor;

void main()
{
    FragColor = vec4(ourColor, 1.0);
}
)";

// Compile shader
unsigned int compileShader(unsigned int type, const char* source)
{
    unsigned int shader = glCreateShader(type);

    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    int success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

    if (!success)
    {
        char infoLog[512];
        glGetShaderInfoLog(shader, 512, nullptr, infoLog);
        std::cerr << "Shader error:\n" << infoLog << std::endl;
    }

    return shader;
}

// Create shader program
unsigned int createShaderProgram()
{
    unsigned int vertexShader =
        compileShader(GL_VERTEX_SHADER, vertexShaderSource);

    unsigned int fragmentShader =
        compileShader(GL_FRAGMENT_SHADER, fragmentShaderSource);

    unsigned int program = glCreateProgram();

    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    int success;
    glGetProgramiv(program, GL_LINK_STATUS, &success);

    if (!success)
    {
        char infoLog[512];
        glGetProgramInfoLog(program, 512, nullptr, infoLog);
        std::cerr << "Program linking error:\n"
                  << infoLog << std::endl;
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    return program;
}

// Resize window callback
void framebufferSizeCallback(
    GLFWwindow* window, int width, int height)
{
    glViewport(0, 0, width, height);
}

int main()
{
    // Initialize GLFW
    if (!glfwInit())
    {
        std::cerr << "Failed to initialize GLFW!" << std::endl;
        return -1;
    }

    // Request OpenGL 3.3 Core
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    // Create window
    GLFWwindow* window = glfwCreateWindow(
        WIDTH,
        HEIGHT,
        "IllusionLab 3D - First OpenGL Application",
        nullptr,
        nullptr
    );

    if (!window)
    {
        std::cerr << "Failed to create OpenGL window!" << std::endl;
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);

    glfwSetFramebufferSizeCallback(
        window, framebufferSizeCallback
    );

    // Load OpenGL functions
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress))
    {
        std::cerr << "Failed to initialize GLAD!" << std::endl;
        glfwTerminate();
        return -1;
    }

    std::cout << "OpenGL initialized successfully!" << std::endl;
    std::cout << "Renderer: "
              << glGetString(GL_RENDERER) << std::endl;

    glEnable(GL_DEPTH_TEST);

    // Cube vertices: position + colour
    float vertices[] = {
        // Back face
        -0.5f,-0.5f,-0.5f,  1,0,0,
         0.5f,-0.5f,-0.5f,  0,1,0,
         0.5f, 0.5f,-0.5f,  0,0,1,
         0.5f, 0.5f,-0.5f,  0,0,1,
        -0.5f, 0.5f,-0.5f,  1,1,0,
        -0.5f,-0.5f,-0.5f,  1,0,0,

        // Front face
        -0.5f,-0.5f, 0.5f,  1,0,1,
         0.5f,-0.5f, 0.5f,  0,1,1,
         0.5f, 0.5f, 0.5f,  1,0.5f,0,
         0.5f, 0.5f, 0.5f,  1,0.5f,0,
        -0.5f, 0.5f, 0.5f,  0.5f,1,0,
        -0.5f,-0.5f, 0.5f,  1,0,1,

        // Left face
        -0.5f, 0.5f, 0.5f,  1,0,0,
        -0.5f, 0.5f,-0.5f,  0,1,0,
        -0.5f,-0.5f,-0.5f,  0,0,1,
        -0.5f,-0.5f,-0.5f,  0,0,1,
        -0.5f,-0.5f, 0.5f,  1,1,0,
        -0.5f, 0.5f, 0.5f,  1,0,0,

        // Right face
         0.5f, 0.5f, 0.5f,  0,1,1,
         0.5f, 0.5f,-0.5f,  1,0,1,
         0.5f,-0.5f,-0.5f,  1,0.5f,0,
         0.5f,-0.5f,-0.5f,  1,0.5f,0,
         0.5f,-0.5f, 0.5f,  0.5f,1,0,
         0.5f, 0.5f, 0.5f,  0,1,1,

        // Bottom face
        -0.5f,-0.5f,-0.5f,  1,0,0,
         0.5f,-0.5f,-0.5f,  0,1,0,
         0.5f,-0.5f, 0.5f,  0,0,1,
         0.5f,-0.5f, 0.5f,  0,0,1,
        -0.5f,-0.5f, 0.5f,  1,1,0,
        -0.5f,-0.5f,-0.5f,  1,0,0,

        // Top face
        -0.5f, 0.5f,-0.5f,  1,0,1,
         0.5f, 0.5f,-0.5f,  0,1,1,
         0.5f, 0.5f, 0.5f,  1,0.5f,0,
         0.5f, 0.5f, 0.5f,  1,0.5f,0,
        -0.5f, 0.5f, 0.5f,  0.5f,1,0,
        -0.5f, 0.5f,-0.5f,  1,0,1
    };

    // Create VAO and VBO
    unsigned int VAO, VBO;

    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);

    glBindVertexArray(VAO);

    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(
        GL_ARRAY_BUFFER,
        sizeof(vertices),
        vertices,
        GL_STATIC_DRAW
    );

    // Position attribute
    glVertexAttribPointer(
        0, 3, GL_FLOAT, GL_FALSE,
        6 * sizeof(float), (void*)0
    );
    glEnableVertexAttribArray(0);

    // Colour attribute
    glVertexAttribPointer(
        1, 3, GL_FLOAT, GL_FALSE,
        6 * sizeof(float),
        (void*)(3 * sizeof(float))
    );
    glEnableVertexAttribArray(1);

    unsigned int shaderProgram = createShaderProgram();

    int mvpLocation = glGetUniformLocation(
        shaderProgram, "MVP"
    );

    // Main rendering loop
    while (!glfwWindowShouldClose(window))
    {
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        {
            glfwSetWindowShouldClose(window, true);
        }

        glClearColor(0.04f, 0.06f, 0.12f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        float time = (float)glfwGetTime();

        glm::mat4 model = glm::rotate(
            glm::mat4(1.0f),
            time,
            glm::vec3(0.5f, 1.0f, 0.0f)
        );

        glm::mat4 view = glm::lookAt(
            glm::vec3(2.0f, 2.0f, 3.0f),
            glm::vec3(0.0f, 0.0f, 0.0f),
            glm::vec3(0.0f, 1.0f, 0.0f)
        );

        int width, height;
        glfwGetFramebufferSize(window, &width, &height);

        if (height == 0) height = 1;

        glm::mat4 projection = glm::perspective(
            glm::radians(45.0f),
            (float)width / (float)height,
            0.1f,
            100.0f
        );

        glm::mat4 MVP = projection * view * model;

        glUseProgram(shaderProgram);

        glUniformMatrix4fv(
            mvpLocation,
            1,
            GL_FALSE,
            glm::value_ptr(MVP)
        );

        glBindVertexArray(VAO);
        glDrawArrays(GL_TRIANGLES, 0, 36);

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    // Cleanup
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glDeleteProgram(shaderProgram);

    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}
