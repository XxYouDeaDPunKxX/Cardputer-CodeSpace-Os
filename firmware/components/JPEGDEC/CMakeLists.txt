idf_component_register(SRCS vendor/JPEGDEC.cpp vendor/s3_simd_444.S vendor/s3_simd_420.S vendor/s3_simd_dequant.S
 INCLUDE_DIRS vendor dsp)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ARDUINO_ARCH_ESP32=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
