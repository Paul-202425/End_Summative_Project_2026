# End-of-module summative project - build and test all five projects.
#   make          build everything
#   make test     run every project's automated tests (about 1 minute)
#   make clean    remove build output (keeps project 1's program and program_debug,
#                 which are deliverables)
.PHONY: all test clean

all:
	$(MAKE) -C project1_elf_bank
	$(MAKE) -C project2_asm_sensor
	cd project3_c_extension && python3 setup.py build_ext --inplace
	$(MAKE) -C project4_library_threads
	$(MAKE) -C project5_event_registration all server_unsafe

test: all
	@echo "=== Project 1: program output ==="
	cd project1_elf_bank && ./program | tail -5
	@echo "=== Project 2: assembly test suite ==="
	$(MAKE) -C project2_asm_sensor test
	@echo "=== Project 3: C extension test program ==="
	cd project3_c_extension && python3 test_sensor_processor.py | tail -1
	@echo "=== Project 4: stress test (20 runs per build) ==="
	cd project4_library_threads && ./tests/stress_test.sh 20
	@echo "=== Project 5: client/server smoke test ==="
	$(MAKE) -C project5_event_registration test

clean:
	$(MAKE) -C project2_asm_sensor clean
	rm -rf project3_c_extension/build project3_c_extension/*.so
	$(MAKE) -C project4_library_threads clean
	$(MAKE) -C project5_event_registration clean
