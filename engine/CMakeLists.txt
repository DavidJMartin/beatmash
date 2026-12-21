add_library(beatmash_engine STATIC
    src/Analysis.cpp
    src/Arrangement.cpp
    src/Metric.cpp
    src/Renderer.cpp
    src/Room.cpp
    src/Tails.cpp
    src/WavIO.cpp
)
target_include_directories(beatmash_engine PUBLIC include)
target_compile_options(beatmash_engine PRIVATE -Wall -Wextra)
set_target_properties(beatmash_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
