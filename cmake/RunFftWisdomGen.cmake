execute_process(
  COMMAND "${TOOL}" "${OUTPUT_DIR}"
  RESULT_VARIABLE result
)

if(NOT result STREQUAL "0")
  message(WARNING
    "FFTW plan measurement did not finish (${result}). The build will continue; "
    "missing plans are measured by the app when it starts or when a grid size is first used.")
endif()
