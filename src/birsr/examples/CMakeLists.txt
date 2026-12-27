build_lib_example(
    NAME birsr-iotj
    SOURCE_FILES birsr-iotj.cc
    LIBRARIES_TO_LINK
        ${libbirsr}
        ${libnr}
        ${liblte}
        ${libbuildings}
        ${libmobility}
        ${libinternet}
        ${libapplications}
        ${libcore}
)
