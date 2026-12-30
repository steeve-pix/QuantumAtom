#include "core/Engine.h"
#include <cstdlib>
#include <iostream>

int main() {
    try {
        Engine engine(AppConfig::loadDefaultLocations());
        double previousTime = glfwGetTime();
        while (!glfwWindowShouldClose(engine.window)) {
            glfwPollEvents();
            const double currentTime = glfwGetTime();
            engine.drawScene(static_cast<float>(currentTime - previousTime));
            glfwSwapBuffers(engine.window);
            previousTime = currentTime;
        }
    } catch (const std::exception &e) {
        std::cerr << "Fatal error: " << e.what() << std::endl;
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
