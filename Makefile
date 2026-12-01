DIRS=task1 task2 task3 task4 task5 task6 task7 task8 cross1 cross2
all:
	@set -e; for d in $(DIRS); do echo "== $$d =="; $(MAKE) -C $$d; done
clean:
	@set -e; for d in $(DIRS); do $(MAKE) -C $$d clean; done
.PHONY: all clean
