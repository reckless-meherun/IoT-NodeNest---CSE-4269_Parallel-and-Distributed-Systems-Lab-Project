#include <iostream>
#include <string>

int main(int argc, char** argv) {
    int id = -1;
    int port = -1;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--id" && i + 1 < argc) id = std::stoi(argv[++i]);
        else if (arg == "--port" && i + 1 < argc) port = std::stoi(argv[++i]);
    }

    std::cout << "node up | id=" << id << " | port=" << port << std::endl;
    return 0;
}
