
#ifndef CAMERA_H
#define CAMERA_H

#include <glm/glm.hpp>

class Camera
{
public:
    glm::vec3 Position;
    glm::vec3 Front;
    glm::vec3 Up;
    glm::vec3 Right;
    glm::vec3 WorldUp;

    float Yaw;
    float Pitch;
    float MovementSpeed;
    float MouseSensitivity;

    Camera(glm::vec3 position);

    glm::mat4 GetViewMatrix();

    void ProcessKeyboard(int direction, float deltaTime);
    void ResetCamera();
    
    void ProcessMouseMovement(
        float xOffset,
        float yOffset
    );

private:
    void UpdateCameraVectors();
};

#endif
