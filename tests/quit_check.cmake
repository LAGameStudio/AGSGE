# request_quit: a cart that asks to quit on frame 30 must end a 600-frame
# headless run there.
file(MAKE_DIRECTORY ${OUT})
execute_process(COMMAND ${SIM} --headless 600 --data ${OUT}/quit-data ${CART}
                OUTPUT_VARIABLE log ERROR_VARIABLE err RESULT_VARIABLE r)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "gsgsim failed (${r}):\n${log}\n${err}")
endif()
if(NOT log MATCHES "cart asked to quit at frame 30\n")
  message(FATAL_ERROR "expected quit at frame 30:\n${log}")
endif()
if(NOT log MATCHES "ran 30 frames")
  message(FATAL_ERROR "run did not stop at frame 30:\n${log}")
endif()
message(STATUS "quit ok")
