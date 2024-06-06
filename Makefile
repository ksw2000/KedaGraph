test: test/*.c core/*.c
	gcc test/bitmap_test.c core/bitmap.c -O3 -g -o bin/bitmap_test
	gcc test/vector_test.c core/vector.c core/config.c -O3 -fopenmp -g -o bin/vector_test
	gcc test/util_test.c core/util.c -O3 -g -o bin/util_test
	gcc test/stack_test.c core/stack.c -O3 -g -o bin/stack_test
	gcc test/simple8b_test.c core/simple8b.c core/time.c -O3 -g -o bin/simple8b_test
	bin/bitmap_test
	bin/vector_test
	bin/util_test
	bin/stack_test
	bin/simple8b_test

preprocess: preprocess/preprocess.c preprocess/preprocess_v.c core/*.c
	gcc preprocess/preprocess.c core/*.c -O3 -o bin/preprocess
	gcc preprocess/preprocess_v.c core/*.c -O3 -o bin/preprocess_v

example/%: example/%.c core/*.c
	@mkdir -p bin/$(@D)
	gcc $@.c core/*.c -O3 -o bin/$@
