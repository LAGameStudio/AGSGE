# Go view of SmartGlow lights must replay gsgrun's writes through gsg-leds.txt:
# unmapped lights stay dark, a light routed to the trackball LED (key_led13)
# drives the trackball ring, and writing 0 there leaves 1 so the trackball
# keeps power. Lumen, after it starts, sets dpad 80, abxy 200, keypad 20,
# trackball 255, coin 0.
file(MAKE_DIRECTORY ${OUT})

function(run_lights name map)
  file(WRITE ${OUT}/${name}-leds.txt "${map}")
  execute_process(COMMAND ${SIM} --headless 200 --data ${OUT}/lights-data --input 120:start
                  --lights go --leds ${OUT}/${name}-leds.txt ${CART}
                  OUTPUT_VARIABLE log RESULT_VARIABLE r)
  if(NOT r EQUAL 0)
    message(FATAL_ERROR "gsgsim failed (${r}):\n${log}")
  endif()
  set(log "${log}" PARENT_SCOPE)
endfunction()

function(expect pattern why)
  if(NOT log MATCHES "${pattern}")
    message(FATAL_ERROR "${why}\nexpected /${pattern}/ in:\n${log}")
  endif()
endfunction()

run_lights(a "# comment\ndpad key_led2\nkeypad key_led11\nabxy key_led13\n")
expect("light dpad cart=80 go=80 -> key_led2\\(unverified\\)" "mapped light should pass through")
expect("light keypad cart=20 go=20 " "dim level should pass through")
expect("light paddle cart=255 go=0 -> unmapped" "unmapped light must stay dark")
expect("light abxy cart=200 go=0 " "abxy routed to the trackball LED must not light the face buttons")
expect("light trackball cart=255 go=200 " "trackball ring must show what abxy wrote to key_led13")
expect("warning line 4: key_led13 is the trackball LED" "wrong-LED line must be named")

run_lights(b "trackball key_led13\ncoin key_led13\n")
expect("light trackball cart=255 go=1 -> key_led13\\(verified\\)" "0 to key_led13 must leave 1 (trackball power)")
expect("sysfs key_led13 = 1" "physical LED value")
