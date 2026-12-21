/* nanokern's first program: argv, printf, malloc large and small */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv)
{
	printf("hello:");
	for (int i = 0; i < argc; i++) printf(" %s", argv[i]);
	printf("\n");
	char *small = malloc(100), *big = malloc(3 << 20);
	strcpy(small, "small block");
	memset(big, 7, 3 << 20);
	long sum = 0;
	for (int i = 0; i < (3 << 20); i += 4096) sum += big[i];
	printf("hello: %s, big block %p sum %ld, HOME=%s\n", small, (void *)big, sum, getenv("HOME"));
	free(big);
	return 0;
}
