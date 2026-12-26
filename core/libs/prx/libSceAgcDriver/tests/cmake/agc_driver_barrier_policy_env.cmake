if(BUILD_TESTING AND TARGET agc_barrier_policy_tests)
    # Merge() reads the environment once per process, so each choice is its own test process.
    add_test(NAME agc_barrier_policy_default COMMAND agc_barrier_policy_tests default)
    set_tests_properties(agc_barrier_policy_default PROPERTIES TIMEOUT 20)
    add_test(NAME agc_barrier_policy_merge COMMAND agc_barrier_policy_tests merge)
    set_tests_properties(agc_barrier_policy_merge PROPERTIES ENVIRONMENT "APS5_MERGE_BARRIERS=1" TIMEOUT 20)
    add_test(NAME agc_barrier_policy_full COMMAND agc_barrier_policy_tests full)
    set_tests_properties(agc_barrier_policy_full PROPERTIES ENVIRONMENT "APS5_FULL_BARRIERS=1" TIMEOUT 20)
endif()
