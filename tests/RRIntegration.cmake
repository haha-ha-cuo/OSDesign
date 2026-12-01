execute_process(
        COMMAND "${OSDESIGN_EXECUTABLE}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error
        TIMEOUT 10)

if(NOT "${result}" STREQUAL "0")
    message(FATAL_ERROR "RR 执行失败：${result}\n${error}\n${output}")
endif()

string(REGEX MATCHALL "\\[t=[0-9]+ PID=[0-9]+\\] READY → RUNNING" dispatches "${output}")
set(expected
        "[t=0 PID=1] READY → RUNNING"
        "[t=2 PID=2] READY → RUNNING"
        "[t=3 PID=3] READY → RUNNING"
        "[t=3 PID=4] READY → RUNNING"
        "[t=4 PID=5] READY → RUNNING"
        "[t=4 PID=1] READY → RUNNING"
        "[t=6 PID=4] READY → RUNNING"
        "[t=8 PID=2] READY → RUNNING"
        "[t=10 PID=1] READY → RUNNING"
        "[t=12 PID=3] READY → RUNNING"
        "[t=14 PID=4] READY → RUNNING"
        "[t=14 PID=5] READY → RUNNING"
        "[t=15 PID=2] READY → RUNNING"
        "[t=15 PID=1] READY → RUNNING"
        "[t=15 PID=3] READY → RUNNING"
        "[t=16 PID=5] READY → RUNNING"
        "[t=16 PID=5] READY → RUNNING")
if(NOT "${dispatches}" STREQUAL "${expected}")
    message(FATAL_ERROR "RR 调度顺序或时刻错误：\n${output}")
endif()

foreach(line IN ITEMS
        "[t=5 PID=2] BLOCK → READY"
        "[t=7 PID=3] BLOCK → READY"
        "[t=9 PID=5] BLOCK → READY"
        "[t=16 PID=5] BLOCK → READY"
        "[t=15] IDLE"
        "PROCESS PID=1 state=END CPU=6 exit=0"
        "PROCESS PID=2 state=END CPU=3 exit=0"
        "PROCESS PID=3 state=END CPU=2 exit=0"
        "PROCESS PID=4 state=END CPU=3 exit=0"
        "PROCESS PID=5 state=END CPU=2 exit=7"
        "SUMMARY finished=5 CPU=16 elapsed=17 idle=1 ready=0 blocked=0")
    string(FIND "${output}" "${line}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "缺少预期结果：${line}\n${output}")
    endif()
endforeach()
