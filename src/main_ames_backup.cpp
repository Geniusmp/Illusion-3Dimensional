
#include <iostream>
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Camera.h"

// Window settings
const unsigned int SCR_WIDTH = 1000;
const unsigned int SCR_HEIGHT = 700;

// Camera
Camera camera(glm::vec3(0.0f, 1.5f, 4.0f));

float deltaTime = 0.0f;
float lastFrame = 0.0f;

// Mouse
float lastX = SCR_WIDTH / 2.0f;
float lastY = SCR_HEIGHT / 2.0f;
bool firstMouse = true;

// Cube vertices
float cubeVertices[] = {
    // Front face
    -0.5f,-0.5f, 0.5f,  0.5f,-0.5f, 0.5f,  0.5f, 0.5f, 0.5f,
    0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f,-0.5f, 0.5f,

    // Back face
    -0.5f,-0.5f,-0.5f, -0.5f, 0.5f,-0.5f,  0.5f, 0.5f,-0.5f,
    0.5f, 0.5f,-0.5f,  0.5f,-0.5f,-0.5f, -0.5f,-0.5f,-0.5f,

    // Left face
    -0.5f,-0.5f,-0.5f, -0.5f,-0.5f, 0.5f, -0.5f, 0.5f, 0.5f,
    -0.5f, 0.5f, 0.5f, -0.5f, 0.5f,-0.5f, -0.5f,-0.5f,-0.5f,

    // Right face
    0.5f,-0.5f,-0.5f, 0.5f, 0.5f,-0.5f, 0.5f, 0.5f, 0.5f,
    0.5f, 0.5f, 0.5f, 0.5f,-0.5f, 0.5f, 0.5f,-0.5f,-0.5f,

    // Top face
    -0.5f, 0.5f,-0.5f, -0.5f, 0.5f, 0.5f,  0.5f, 0.5f, 0.5f,
    0.5f, 0.5f, 0.5f,  0.5f, 0.5f,-0.5f, -0.5f, 0.5f,-0.5f,

    // Bottom face
    -0.5f,-0.5f,-0.5f, 0.5f,-0.5f,-0.5f, 0.5f,-0.5f, 0.5f,
    0.5f,-0.5f, 0.5f, -0.5f,-0.5f, 0.5f, -0.5f,-0.5f,-0.5f
};

// Vertex shader
const char* vertexShaderSource = R"(
#version 330 core

layout (location = 0) in vec3 aPos;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

out vec3 FragPos;

void main()
{
    vec4 worldPosition = model * vec4(aPos, 1.0);
    FragPos = worldPosition.xyz;

    gl_Position = projection * view * worldPosition;
}
)";

// Fragment shader
const char* fragmentShaderSource = R"(
#version 330 core

in vec3 FragPos;

out vec4 FragColor;

uniform vec3 objectColor;
uniform vec3 lightPos;
uniform vec3 lightColor;

void main()
{
    vec3 normal = normalize(cross(dFdx(FragPos), dFdy(FragPos)));

    vec3 lightDirection = normalize(lightPos - FragPos);

    float diffuse = max(abs(dot(normal, lightDirection)), 0.0);

    float ambient = 0.15;

    float lightingStrength = ambient + diffuse * 0.85;

    vec3 lighting = lightingStrength * lightColor;

    vec3 result = objectColor * lighting;

    FragColor = vec4(result, 1.0);
}
)";

// Compile shader
unsigned int compileShader(unsigned int type, const char* source)
{
    unsigned int shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    int success;
    char infoLog[512];

    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);

    if (!success)
    {
        glGetShaderInfoLog(shader, 512, NULL, infoLog);
        std::cout << "Shader compilation error:\n" << infoLog << std::endl;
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

    unsigned int shaderProgram = glCreateProgram();

    glAttachShader(shaderProgram, vertexShader);
    glAttachShader(shaderProgram, fragmentShader);

    glLinkProgram(shaderProgram);

    int success;
    char infoLog[512];

    glGetProgramiv(shaderProgram, GL_LINK_STATUS, &success);

    if (!success)
    {
        glGetProgramInfoLog(shaderProgram, 512, NULL, infoLog);
        std::cout << "Shader linking error:\n" << infoLog << std::endl;
    }

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    return shaderProgram;
}

// Keyboard controls
void processInput(GLFWwindow* window)
{
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, true);

    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
        camera.ProcessKeyboard(0, deltaTime);

    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
        camera.ProcessKeyboard(1, deltaTime);

    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
        camera.ProcessKeyboard(2, deltaTime);

    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
        camera.ProcessKeyboard(3, deltaTime);

    // Reset camera position and orientation
    if (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS)
        camera.ResetCamera();
}

// Mouse movement
void mouseCallback(GLFWwindow* window, double xpos, double ypos)
{
    if (firstMouse)
    {
        lastX = (float)xpos;
        lastY = (float)ypos;
        firstMouse = false;
    }

    float xOffset = (float)xpos - lastX;
    float yOffset = lastY - (float)ypos;

    lastX = (float)xpos;
    lastY = (float)ypos;

    camera.ProcessMouseMovement(xOffset, yOffset);
}

// Draw a box
void drawBox(
    unsigned int shaderProgram,
    unsigned int VAO,
    glm::mat4 view,
    glm::mat4 projection,
    glm::vec3 position,
    glm::vec3 scale,
    glm::vec3 color)
{
    glm::mat4 model = glm::mat4(1.0f);

    model = glm::translate(model, position);
    model = glm::scale(model, scale);

    glUniformMatrix4fv(
        glGetUniformLocation(shaderProgram, "model"),
        1, GL_FALSE, &model[0][0]);

    glUniform3f(
        glGetUniformLocation(shaderProgram, "objectColor"),
        color.r, color.g, color.b);

    glBindVertexArray(VAO);

    glDrawArrays(GL_TRIANGLES, 0, 36);
}

int main()
{
    // Initialize GLFW
    if (!glfwInit())
    {
        std::cout << "Failed to initialize GLFW" << std::endl;
        return -1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    // Create window
    GLFWwindow* window = glfwCreateWindow(
        SCR_WIDTH,
        SCR_HEIGHT,
        "IllusionLab 3D - Interactive Room",
        NULL,
        NULL);

    if (window == NULL)
    {
        std::cout << "Failed to create GLFW window" << std::endl;
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);

    // Load OpenGL functions
    if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress))
    {
        std::cout << "Failed to initialize GLAD" << std::endl;
        glfwTerminate();
        return -1;
    }

    // Mouse controls
    glfwSetCursorPosCallback(window, mouseCallback);
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    // Enable depth testing
    glEnable(GL_DEPTH_TEST);

    // Create shaders
    unsigned int shaderProgram = createShaderProgram();

    // Create VAO and VBO
    unsigned int VAO, VBO;

    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);

    glBindVertexArray(VAO);

    glBindBuffer(GL_ARRAY_BUFFER, VBO);

    glBufferData(
        GL_ARRAY_BUFFER,
        sizeof(cubeVertices),
        cubeVertices,
        GL_STATIC_DRAW);

    glVertexAttribPointer(
        0, 3, GL_FLOAT, GL_FALSE,
        3 * sizeof(float), (void*)0);

    glEnableVertexAttribArray(0);

    // Main render loop
    while (!glfwWindowShouldClose(window))
    {
        float currentFrame = (float)glfwGetTime();

        deltaTime = currentFrame - lastFrame;
        lastFrame = currentFrame;

        processInput(window);

        // Clear screen
        glClearColor(0.08f, 0.08f, 0.12f, 1.0f);

        glClear(
            GL_COLOR_BUFFER_BIT |
            GL_DEPTH_BUFFER_BIT);

        glUseProgram(shaderProgram);

        // Set light properties
        glUniform3f(
            glGetUniformLocation(shaderProgram, "lightPos"),
            0.0f, 4.0f, 2.0f);

        glUniform3f(
            glGetUniformLocation(shaderProgram, "lightColor"),
            1.0f, 1.0f, 1.0f);

        // Camera view
        glm::mat4 view = camera.GetViewMatrix();

        // Perspective projection
        glm::mat4 projection = glm::perspective(
            glm::radians(60.0f),
            (float)SCR_WIDTH / (float)SCR_HEIGHT,
            0.1f,
            100.0f);

        glUniformMatrix4fv(
            glGetUniformLocation(shaderProgram, "view"),
            1, GL_FALSE, &view[0][0]);

        glUniformMatrix4fv(
            glGetUniformLocation(shaderProgram, "projection"),
            1, GL_FALSE, &projection[0][0]);

        // FLOOR
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(0.0f, -0.1f, -2.0f),
            glm::vec3(10.0f, 0.2f, 10.0f),
            glm::vec3(0.35f, 0.35f, 0.40f));

        // BACK WALL
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(0.0f, 1.5f, -7.0f),
            glm::vec3(10.0f, 3.0f, 0.2f),
            glm::vec3(0.65f, 0.45f, 0.35f));

        // LEFT WALL
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(-5.0f, 1.5f, -2.0f),
            glm::vec3(0.2f, 3.0f, 10.0f),
            glm::vec3(0.35f, 0.50f, 0.65f));

        // RIGHT WALL
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(5.0f, 1.5f, -2.0f),
            glm::vec3(0.2f, 3.0f, 10.0f),
            glm::vec3(0.50f, 0.60f, 0.40f));

        // CENTER OBJECT
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(0.0f, 0.8f, -2.0f),
            glm::vec3(1.0f, 1.6f, 1.0f),
            glm::vec3(0.85f, 0.25f, 0.20f));

        // NEAR OBJECT - Green
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(-2.5f, 0.8f, 0.0f),
            glm::vec3(1.0f, 1.6f, 1.0f),
            glm::vec3(0.20f, 0.80f, 0.30f));

        // FAR OBJECT - Blue
        drawBox(shaderProgram, VAO, view, projection,
            glm::vec3(2.5f, 0.8f, -5.0f),
            glm::vec3(1.0f, 1.6f, 1.0f),
            glm::vec3(0.20f, 0.40f, 0.90f));

        glfwSwapBuffers(window);
        glfwPollEvents();
    }

    // Cleanup
    glDeleteVertexArrays(1, &VAO);
    glDeleteBuffers(1, &VBO);
    glDeleteProgram(shaderProgram);

    glfwTerminate();

    return 0;
}
