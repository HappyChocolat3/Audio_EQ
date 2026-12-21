/* The C API from plain C (as P/Invoke sees it). */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aeq/capi.h"

static int failed = 0;
#define CHECK(c) do { if (!(c)) { ++failed; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
    AeqProfile p, q;
    char buf[4096];
    double freqs[2] = {1000.0, 31.0}, db[2];
    int i, found = 0;

    CHECK(aeq_api_version() == AEQ_API_VERSION);
    CHECK(aeq_profile_size() == (int)sizeof(AeqProfile));

    aeq_profile_default(&p);
    CHECK(strcmp(p.name, "Flat") == 0);
    CHECK(p.limiter == 1);
    CHECK(fabs(p.stereoWidth - 1.0) < 1e-9);

    CHECK(aeq_profile_parse("Name: Test\nPreamp: -3 dB\nFilter 1: ON PK Fc 1000 Hz Gain 6 dB Q 1\n", &p));
    CHECK(strcmp(p.name, "Test") == 0);
    CHECK(p.numFilters == 1);
    aeq_profile_response(&p, 48000, freqs, db, 2);
    CHECK(fabs(db[0] - 3.0) < 0.01);
    CHECK(fabs(db[1] + 3.0) < 0.05);

    p.smartBassDb = 4;
    p.graphicDb[3] = 2;
    aeq_profile_set_environment(&p, 3);
    CHECK(p.reverbWet > 0);
    i = aeq_profile_write(&p, buf, sizeof buf);
    CHECK(i > 0 && i < (int)sizeof buf);
    aeq_profile_default(&q);
    CHECK(aeq_profile_parse(buf, &q));
    CHECK(fabs(q.smartBassDb - 4) < 1e-9);
    CHECK(fabs(q.graphicDb[3] - 2) < 1e-9);
    CHECK(q.environment == 3);
    CHECK(q.numFilters == 1);

    /* Truncation is safe and reports the needed size. */
    CHECK(aeq_profile_write(&p, buf, 8) == i);
    CHECK(strlen(buf) == 7);

    for (i = 0; i < aeq_preset_count(); ++i) {
        CHECK(aeq_preset_get(i, &q));
        if (strcmp(q.name, "Creative Stage SE") == 0) found = 1;
    }
    CHECK(found);
    CHECK(!aeq_preset_get(-1, &q));

    printf("capi: %s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
