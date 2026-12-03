ss_add_test(record DEPS record)
target_include_directories(test_record PRIVATE ${SS_ROOT}/third_party)
find_package(Threads REQUIRED)
target_link_libraries(test_record PRIVATE Threads::Threads)
