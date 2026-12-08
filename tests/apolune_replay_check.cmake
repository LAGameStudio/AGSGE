# Runs Apolune 1K GSG with scripted input while recording, replays recording, and
# requires both final frames to be byte-identical.
file(MAKE_DIRECTORY ${OUT})
set(_script --input 5:key=1 --input 10:key=2 --input 20:start --input 40:x+up --input 60:x+right
            --input 90:paddle=9000 --input 120:ball=40,-20 --input 150:y+x --input 200:x+a --input 260:x+left
            --input 320:x+up --input 380:r1 --input 400:x --input 440:y --input 500:x+down --input 560:key=3)
execute_process(COMMAND ${SIM} --headless 600 --data ${OUT}/data ${_script}
                --record ${OUT}/apolune.gsgrec --screenshot ${OUT}/live.bmp ${CART} RESULT_VARIABLE r1)
execute_process(COMMAND ${SIM} --headless 600 --data ${OUT}/data
                --replay ${OUT}/apolune.gsgrec --screenshot ${OUT}/replay.bmp ${CART} RESULT_VARIABLE r2)
if(NOT r1 EQUAL 0 OR NOT r2 EQUAL 0)
  message(FATAL_ERROR "gsgsim failed: live=${r1} replay=${r2}")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/live.bmp ${OUT}/replay.bmp RESULT_VARIABLE same)
if(NOT same EQUAL 0)
  message(FATAL_ERROR "replay diverged from live run")
endif()
message(STATUS "replay matches live run")
