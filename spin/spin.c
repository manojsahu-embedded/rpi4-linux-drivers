/* spin.c - a user-space busy loop with two named functions */
volatile unsigned long counter;

void __attribute__((noinline)) spin_add(void)
{
	for (int i = 0; i < 100000; i++)
		counter++;			/* line 7 */
}

void __attribute__((noinline)) spin_mul(void)
{
	for (int i = 0; i < 100000; i++)
		counter = counter * 3 + 1;	/* line 13 */
}

int main(void)
{
	for (;;) {
		spin_add();
		spin_mul();
	}
}
