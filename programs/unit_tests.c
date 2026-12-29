#include <tests/unit_tests.h>

int
main(int argc, char **argv)
{
        struct tap_t tap;

        if (test_snippets() == RES_ERROR)
                return EXIT_FAILURE;

        tap_init(&tap, stderr, -1);

        initialize_program();
        test_locations(&tap);
        test_unpack(&tap);
        test_dict(&tap);
        end_program();

        tap_end_tests(&tap);

        return tap_nr_error(&tap) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

