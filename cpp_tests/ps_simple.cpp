#include <psthread.h>
#include <atomic>
#include <iostream>
#include <cstdlib>

class Worker
{
public:
	static std::atomic<int> completed;

	static void run(void *arg)
	{
        completed.fetch_add(1, std::memory_order_relaxed);
	}
};

std::atomic<int> Worker::completed{0};

int main()
{
	constexpr int NVPS = 4;
	constexpr int NTHREADS = 1000;

	psthread_t threads[NTHREADS];

	if (psthread_init(NVPS, 0) != 0)
		return EXIT_FAILURE;

	for (int i = 0; i < NTHREADS; ++i) {
		if (psthread_create(&threads[i], nullptr, Worker::run, nullptr) != 0)
			return EXIT_FAILURE;

		if (psthread_enqueue(threads[i], -1) != 0)
			return EXIT_FAILURE;
	}

	psthread_waitall();

	std::cout << "Completed: " << Worker::completed.load() << " / " << NTHREADS << '\n';

	return Worker::completed.load() == NTHREADS ? EXIT_SUCCESS : EXIT_FAILURE;
}
