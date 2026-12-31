#include <catch2/catch_test_macros.hpp>
#include "a11y/SpokenFormat.h"

TEST_CASE ("telescope: spoken integers round without negative zero", "[telescope][a11y]")
{
    using telescope::spoken::trimmed;
    CHECK (trimmed (11.538f, 0) == "12");
    CHECK (trimmed (10.0f, 0) == "10");
    CHECK (trimmed (-0.01f, 0) == "0");
    CHECK (trimmed (-0.0f, 0) == "0");
    CHECK (trimmed (-1.6f, -1) == "-2");
}

TEST_CASE ("telescope: spoken filter Q uses whole numbers from ten", "[telescope][a11y]")
{
    using telescope::spoken::filterQ;
    CHECK (filterQ (0.273) == "0.27");
    CHECK (filterQ (9.42) == "9.4");
    CHECK (filterQ (10.0) == "10");
    CHECK (filterQ (11.538) == "12");
}
