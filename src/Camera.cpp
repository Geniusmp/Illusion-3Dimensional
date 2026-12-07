
#include "Camera.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>

Camera::Camera(glm::vec3 position)
{
    Position = position;

    WorldUp = glm::vec3(0, 1, 0);

    Yaw = -90.0f;
    Pitch = 0.0f;

    MovementSpeed = 4.0f;
    MouseSensitivity = 0.1f;

    UpdateCameraVectors();
}

glm::mat4 Camera::GetViewMatrix()
{
    return glm::lookAt(
        Position,
        Position + Front,
        Up
    );
}

void Camera::ProcessKeyboard(
    int direction,
    float deltaTime)
{
    float velocity = MovementSpeed * deltaTime;

    if (direction == 0)
        Position += Front * velocity;

    if (direction == 1)
        Position -= Front * velocity;

    if (direction == 2)
        Position -= Right * velocity;

    if (direction == 3)
        Position += Right * velocity;
}
void Camera::ResetCamera()
{
    Position = glm::vec3(0.0f, 1.5f, 4.0f);

    Yaw = -90.0f;
    Pitch = 0.0f;

    UpdateCameraVectors();
}

void Camera::ProcessMouseMovement(
    float xOffset,
    float yOffset)
{
    Yaw += xOffset * MouseSensitivity;
    Pitch += yOffset * MouseSensitivity;

    Pitch = std::clamp(Pitch, -89.0f, 89.0f);

    UpdateCameraVectors();
}

void Camera::UpdateCameraVectors()
{
    glm::vec3 front;

    front.x = cos(glm::radians(Yaw)) *
              cos(glm::radians(Pitch));

    front.y = sin(glm::radians(Pitch));

    front.z = sin(glm::radians(Yaw)) *
              cos(glm::radians(Pitch));

    Front = glm::normalize(front);

    Right = glm::normalize(
        glm::cross(Front, WorldUp)
    );

    Up = glm::normalize(
        glm::cross(Right, Front)
    );
}
