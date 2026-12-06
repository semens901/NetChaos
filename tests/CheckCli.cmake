cmake_minimum_required(VERSION 3.20)

function(check_cli expected_exit expected_out expected_err)
    execute_process(
        COMMAND "${NETCHAOS}" ${ARGN}
        RESULT_VARIABLE actual_exit
        OUTPUT_VARIABLE actual_out
        ERROR_VARIABLE actual_err
        TIMEOUT 5
    )
    foreach(field IN ITEMS exit out err)
        if(field STREQUAL "exit" OR expected_${field} STREQUAL "")
            if(actual_${field} STREQUAL expected_${field})
                continue()
            endif()
        else()
            string(FIND "${actual_${field}}" "${expected_${field}}" position)
            if(NOT position EQUAL -1)
                continue()
            endif()
        endif()
        message(FATAL_ERROR "netchaos ${ARGN}: expected ${field} '${expected_${field}}', got '${actual_${field}}'")
    endforeach()
endfunction()

foreach(flag IN ITEMS -h --help)
    check_cli(0 "Usage: netchaos <command>" "" ${flag})
    foreach(command IN ITEMS apply status reset)
        check_cli(0 "Usage: netchaos ${command} --interface" "" ${command} ${flag})
    endforeach()
endforeach()

check_cli(1 "" "apply: network operation is not implemented" apply --interface=nonexistent-example --delay 200ms --jitter 300ms)
check_cli(1 "" "apply: network operation is not implemented" apply --interface=nonexistent-example --loss 99.999999999999999999)
check_cli(1 "" "status: network operation is not implemented" status --interface=nonexistent-example)
check_cli(1 "" "reset: network operation is not implemented" reset --interface=nonexistent-example)

check_cli(2 "" "specify a command")
check_cli(2 "" "unknown command" unknown)
check_cli(2 "" "required --interface" reset)
check_cli(2 "" "missing value for --interface" status --interface)
check_cli(2 "" "--interface must not be empty" status --interface=)
check_cli(2 "" "--delay is only supported by apply" status --interface=example --delay 1s)
check_cli(2 "" "--jitter requires a positive --delay" apply --interface=example --jitter 50ms)
check_cli(2 "" "specify a positive --delay or --loss" apply --interface=example --delay 0ms --loss 0.00)
check_cli(2 "" "--delay is out of range" apply --interface=example --delay 60001ms)
check_cli(2 "" "--loss is out of range" apply --interface=example --loss 100.0001)