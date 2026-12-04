# OpenSSL 3.5.10 (libs/openssl, the release as published): the TLS library
# under our libcurl (mk/curl.mk), for the app's downloads over HTTPS. Its own
# Configure + make, out of tree, static: the two libraries alone (no command
# line program, no tests, no documentation). Switched off: everything that
# loads code or settings at run time (modules, engines, the configuration
# file: nothing on the machine can change what our copy does), the legacy
# provider, QUIC, SSL 3, compression, and what asks for a terminal.
#
# The same optimised build in debug and release: it is not our code.
# Its Configure script is perl (a tool of the host the build needs).

OPENSSL_SRC := $(LIBS)/openssl
OPENSSL     := $(BUILD)/openssl/install

# (--openssldir: where it would look for a configuration file and a
# certificate list of its own. Neither is used: the configuration file is
# never loaded, and the certificate list is named by our code, net/fetch.cpp)
OPENSSL_ARGS := no-shared no-pinshared no-tests no-apps no-docs no-module no-dso no-engine no-legacy \
  no-autoload-config no-ui-console no-quic no-ssl3 no-comp no-zlib no-srp no-sctp no-ktls no-uplink \
  -fPIC --release --prefix=$(OPENSSL) --libdir=lib --openssldir=$(OPENSSL)/ssl
$(call args_stamp,$(BUILD)/openssl/args,$(OPENSSL_ARGS))

$(BUILD)/openssl/.installed: $(BUILD)/openssl/args
	@mkdir -p $(BUILD)/openssl/build
	cd $(BUILD)/openssl/build && perl $(OPENSSL_SRC)/Configure $(OPENSSL_ARGS) > $(BUILD)/openssl/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/openssl/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/openssl/build -j$(JOBS) build_libs > $(BUILD)/openssl/build.log 2>&1 \
	    || { grep -B2 -A12 "rror" $(BUILD)/openssl/build.log | head -60; exit 1; }
	$(MAKE) -C $(BUILD)/openssl/build install_dev >> $(BUILD)/openssl/build.log 2>&1 \
	    || { tail -30 $(BUILD)/openssl/build.log; exit 1; }
	touch $@
