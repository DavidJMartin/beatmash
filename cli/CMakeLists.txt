add_executable(beatmash-cli main.cpp TestLoop.cpp)
target_link_libraries(beatmash-cli PRIVATE beatmash_engine)
target_compile_options(beatmash-cli PRIVATE -Wall -Wextra)
