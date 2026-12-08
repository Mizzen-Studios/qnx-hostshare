PYTHON ?= python3
CC ?= cc
QCC ?= qcc
BUILD_DIR ?= .local
HOST_FLAGS = -std=c11 -Wall -Wextra -Werror -pedantic
CORE = core/transport.c core/protocol.c
NATIVE = native/qnx_hostshare.c native/mount_checksum.c native/conformance.c

.PHONY: host-check qnx
host-check:
	PYTHONPATH=src $(PYTHON) -B -m unittest discover -s tests -v
	mkdir -p "$(BUILD_DIR)"
	$(CC) $(HOST_FLAGS) -Icore $(CORE) tests/test_core.c -o "$(BUILD_DIR)/test-core"
	"$(BUILD_DIR)/test-core"
	$(CC) $(HOST_FLAGS) -Icore core/protocol.c core/backend_ipc.c tests/test_backend_ipc.c -o "$(BUILD_DIR)/test-backend-ipc"
	"$(BUILD_DIR)/test-backend-ipc"
	$(CC) $(HOST_FLAGS) -Icore core/protocol.c core/backend_ipc.c core/rpc_worker.c tests/test_rpc_worker.c -o "$(BUILD_DIR)/test-rpc-worker"
	"$(BUILD_DIR)/test-rpc-worker"
	$(CC) $(HOST_FLAGS) -Icore tests/test_change_watch.c -o "$(BUILD_DIR)/test-change-watch"
	"$(BUILD_DIR)/test-change-watch"
	$(CC) $(HOST_FLAGS) -Icore core/host_supervisor.c tests/test_host_supervisor.c -o "$(BUILD_DIR)/test-host-supervisor"
	"$(BUILD_DIR)/test-host-supervisor"
	$(CC) $(HOST_FLAGS) -D_DEFAULT_SOURCE -Icore tests/test_idle_barrier.c -o "$(BUILD_DIR)/test-idle-barrier"
	"$(BUILD_DIR)/test-idle-barrier"
	$(CC) $(HOST_FLAGS) -Icore tests/test_post_reap.c -o "$(BUILD_DIR)/test-post-reap"
	"$(BUILD_DIR)/test-post-reap"
	$(CC) $(HOST_FLAGS) -Icore tests/test_handoff_config.c -o "$(BUILD_DIR)/test-config"
	"$(BUILD_DIR)/test-config"
	$(CC) $(HOST_FLAGS) -c native/conformance.c -o "$(BUILD_DIR)/conformance.o"
	sh -n tools/run-native-readonly.sh
	$(PYTHON) -B tools/run-native-readonly.py --help >/dev/null
	sh -n tools/run-native-suite.sh
	bash -n tools/build-split-r1.sh
	$(PYTHON) -B tools/run-native-suite.py --help >/dev/null
	git diff --check

qnx:
	mkdir -p "$(BUILD_DIR)"
	$(QCC) -Vgcc_ntox86_64 -std=gnu11 -O0 -g0 -Wall -Wextra -Werror \
	  -Wno-misleading-indentation -Icore $(NATIVE) $(CORE) core/backend_ipc.c core/rpc_worker.c \
	  -o "$(BUILD_DIR)/qnx_hostshare" -lpci -lsocket
