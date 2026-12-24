add_library(beat_rearranger_engine STATIC
    src/Analysis.cpp
    src/Arrangement.cpp
    src/Metric.cpp
    src/Renderer.cpp
    src/Room.cpp
    src/Tails.cpp
    src/WavIO.cpp
)
target_include_directories(beat_rearranger_engine PUBLIC include)
target_compile_options(beat_rearranger_engine PRIVATE -Wall -Wextra)
set_target_properties(beat_rearranger_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
