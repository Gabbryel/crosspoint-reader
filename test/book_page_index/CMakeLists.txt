add_executable(BookPageIndexTest
  BookPageIndexTest.cpp
  ${REPO_ROOT}/src/activities/reader/BookPageIndex.cpp
)

# The library builder's in-memory HalStorage covers the open/write/rename calls the table uses.
target_include_directories(BookPageIndexTest PRIVATE
  ${REPO_ROOT}/src/activities/reader
  ${REPO_ROOT}/test/library_builder/stubs
)

target_link_libraries(BookPageIndexTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(BookPageIndexTest)
