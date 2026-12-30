idf_component_register(
    SRCS
        "local_renderer.cpp"
        "local_presenter.cpp"
        "desktop_image.cpp"
        "desktop_frame.cpp"
    INCLUDE_DIRS
        "include"
    REQUIRES
        csos_core
    PRIV_REQUIRES
        M5GFX
        JPEGDEC
)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
