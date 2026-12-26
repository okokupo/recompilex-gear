if(BUILD_TESTING AND TARGET agc_mesh_path_policy_tests)
    # SkipUnsupported() reads the environment once per process, so each choice is its own test process.
    add_test(NAME agc_mesh_path_policy_default COMMAND agc_mesh_path_policy_tests default)
    set_tests_properties(agc_mesh_path_policy_default PROPERTIES TIMEOUT 20)
    add_test(NAME agc_mesh_path_policy_zero COMMAND agc_mesh_path_policy_tests zero)
    set_tests_properties(agc_mesh_path_policy_zero PROPERTIES ENVIRONMENT "APS5_NO_SKIP_UNSUPPORTED_MESH=0" TIMEOUT 20)
    add_test(NAME agc_mesh_path_policy_off COMMAND agc_mesh_path_policy_tests off)
    set_tests_properties(agc_mesh_path_policy_off PROPERTIES ENVIRONMENT "APS5_NO_SKIP_UNSUPPORTED_MESH=1" TIMEOUT 20)
endif()
