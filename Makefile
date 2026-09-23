.PHONY: all build release test clean

all: build

build:
	./scripts/build.sh

release:
	./build-release.sh

test:
	./tests/run.sh

clean:
	./scripts/clean.sh
