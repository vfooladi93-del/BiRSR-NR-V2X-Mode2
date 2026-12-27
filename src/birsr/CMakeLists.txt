build_lib(
    LIBNAME birsr
    SOURCE_FILES
        model/birsr-job-tag.cc
    HEADER_FILES
        model/birsr-job-tag.h
    LIBRARIES_TO_LINK
        ${libcore}
        ${libnetwork}
)
