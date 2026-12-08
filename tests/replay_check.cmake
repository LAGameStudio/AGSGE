# Runs Lumen with scripted input while recording, replays recording, and
# requires both final frames to be byte-identical.
file(MAKE_DIRECTORY ${OUT})
set(_script --input 60:start --input 90:paddle=9000 --input 120:ball=150,-80 --input 130:a
            --input 260:ball=-260,120 --input 270:a+left --input 400:paddle=-15000 --input 420:b)
execute_process(COMMAND ${SIM} --headless 600 --data ${OUT}/data ${_script}
                --record ${OUT}/lumen.gsgrec --screenshot ${OUT}/live.bmp ${CART} RESULT_VARIABLE r1)
execute_process(COMMAND ${SIM} --headless 600 --data ${OUT}/data
                --replay ${OUT}/lumen.gsgrec --screenshot ${OUT}/replay.bmp ${CART} RESULT_VARIABLE r2)
if(NOT r1 EQUAL 0 OR NOT r2 EQUAL 0)
  message(FATAL_ERROR "gsgsim failed: live=${r1} replay=${r2}")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/live.bmp ${OUT}/replay.bmp RESULT_VARIABLE same)
if(NOT same EQUAL 0)
  message(FATAL_ERROR "replay diverged from live run")
endif()
message(STATUS "replay matches live run")
