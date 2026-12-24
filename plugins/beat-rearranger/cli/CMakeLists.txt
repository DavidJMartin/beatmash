add_executable(beat-rearranger-cli main.cpp TestLoop.cpp)
target_link_libraries(beat-rearranger-cli PRIVATE beat_rearranger_engine)
target_compile_options(beat-rearranger-cli PRIVATE -Wall -Wextra)
