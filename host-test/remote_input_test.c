//
// remote_input_test.c
//
// Regression test for independently injected remote keys in the active-low
// MSX PPI matrix. Physical and remote inputs must combine without clobbering
// one another when either source releases a key.
//

#include <stdio.h>
#include <msx.h>

static int s_nChecks;
static int s_nFailures;

static void check (int bCondition, const char *pName)
{
	s_nChecks++;
	if (!bCondition)
	{
		s_nFailures++;
		printf ("FAIL: %s\n", pName);
	}
}

int main (void)
{
	MSX_Machine *pMachine = msx_create_profile (MSX_MACHINE_MSX1);
	if (pMachine == 0)
	{
		fprintf (stderr, "could not create MSX1 machine\n");
		return 2;
	}

	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFF,
	       "all keys released initially");

	msx_ppi_set_ec (pMachine, MSX_EC_0, 1);
	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFE,
	       "physical key active-low");

	msx_ppi_set_remote_ec (pMachine, MSX_EC_1, 1);
	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFC,
	       "remote key combines with physical key");

	msx_ppi_set_remote_ec (pMachine, MSX_EC_1, 0);
	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFE,
	       "remote release preserves physical key");

	msx_ppi_set_remote_ec (pMachine, MSX_EC_0, 1);
	msx_ppi_set_ec (pMachine, MSX_EC_0, 0);
	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFE,
	       "physical release preserves same remote key");

	msx_ppi_set_remote_ec (pMachine, MSX_EC_0, 0);
	check (pMachine->bus.read_io (pMachine->bus.ref, 0xA9) == 0xFF,
	       "all sources released");

	msx_destroy (pMachine);
	printf ("remote_input_test: %d checks, %d failed\n", s_nChecks, s_nFailures);
	return s_nFailures == 0 ? 0 : 1;
}
