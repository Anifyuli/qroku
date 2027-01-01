
# The robot's second device, added to the copy of the project by run.sh.
add_executable(device ${ROBOT}/device.cpp)
target_link_libraries(device PRIVATE core)
target_include_directories(device PRIVATE src)
