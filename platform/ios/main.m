// The game itself is in build/ios/libkq8.a; its main() comes from src/main.cpp by way of SDL.
int SDL_main(int, char **);
int (*const kq8_entry)(int, char **) = SDL_main; // so that the linker looks for it
