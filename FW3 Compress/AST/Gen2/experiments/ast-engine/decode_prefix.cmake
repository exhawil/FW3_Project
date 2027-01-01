# The two checked end handlers already implement dictionary copies, including
# matches that start in a dictionary and continue into the current prefix.
# Move that decision before the first literal store, while litPtr is unchanged.
string(REGEX MATCHALL "iLitEnd > litLimit \\|\\|" sites "${code}")
list(LENGTH sites count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "Expected regular and split literal bounds checks")
endif()
mark("iLitEnd > litLimit ||"
     "sequence.offset > (size_t)(oLitEnd - prefixStart) || iLitEnd > litLimit ||")
# Only remove the two fast-path copies. The slow handlers use different
# labels and must retain their offset validation and spanning copy logic.
foreach(path IN ITEMS regular split)
    string(FIND "${code}" "    /* Copy Match */\n    if (sequence.offset > (size_t)(oLitEnd - prefixStart)) {" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing ${path} dictionary path")
    endif()
    string(SUBSTRING "${code}" ${begin} -1 tail)
    string(FIND "${tail}" "    /* Match within prefix of 1 or more bytes */" length)
    if(length LESS 1 OR length GREATER 1024)
        message(FATAL_ERROR "Unexpected ${path} dictionary path")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} section)
    mark("${section}" "")
endforeach()
mark("sequence.offset >= 32 && op == oLitEnd" "sequence.offset >= 32")
