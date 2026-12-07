# Runs git-clang-format on the lines changed since BASE (cmake -P, from the format targets).
# git-clang-format exits 1 when it changed files; that is success here.
execute_process(
    COMMAND ${GCF} --binary ${CF} --extensions h,cpp --force ${BASE} -- src tests tools
    WORKING_DIRECTORY ${SRC}
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0 AND NOT rc EQUAL 1)
    message(FATAL_ERROR "git-clang-format failed (exit ${rc})")
endif()
