# curl 8.23.0 (libs/curl, the release as published): libcurl, for the app's
# downloads (src/net/fetch.cpp: the Japanese dictionary the romaji list is
# made from, the models). Its own CMake build, out of tree, static: the
# library alone (no curl program, no documentation, no tests), HTTP and
# HTTPS only, TLS through our OpenSSL (mk/openssl.mk). Nothing installed on
# the host is looked for or picked up: no compression, HTTP/2, HTTP/3, name
# libraries or other protocols, and no certificate list found at build time
# (our code names the machine's list when it runs).
#
# The same optimised build in debug and release: it is not our code.

CURL_SRC := $(LIBS)/curl
CURL     := $(BUILD)/curl/install

CURL_OFF := BUILD_SHARED_LIBS BUILD_CURL_EXE BUILD_LIBCURL_DOCS BUILD_MISC_DOCS ENABLE_CURL_MANUAL BUILD_TESTING \
  BUILD_EXAMPLES CURL_BUILD_EVERYTHING PICKY_COMPILER CURL_USE_PKGCONFIG CURL_USE_CMAKECONFIG CURL_ZLIB CURL_BROTLI \
  CURL_ZSTD USE_NGHTTP2 USE_NGTCP2 USE_QUICHE USE_LIBIDN2 CURL_USE_LIBPSL CURL_USE_LIBSSH2 CURL_USE_LIBSSH \
  CURL_USE_GSSAPI CURL_USE_LIBUV ENABLE_ARES CURL_CA_FALLBACK ENABLE_UNIX_SOCKETS
# (every protocol but HTTP and HTTPS is switched off by its name)
CURL_ON := BUILD_STATIC_LIBS CURL_USE_OPENSSL CURL_DISABLE_OPENSSL_AUTO_LOAD_CONFIG CURL_DISABLE_NETRC \
  CURL_DISABLE_ALTSVC CURL_DISABLE_HSTS CURL_DISABLE_DOH CURL_DISABLE_AWS CURL_DISABLE_KERBEROS_AUTH \
  CURL_DISABLE_NEGOTIATE_AUTH CURL_DISABLE_DICT CURL_DISABLE_FILE CURL_DISABLE_FTP CURL_DISABLE_GOPHER \
  CURL_DISABLE_IMAP CURL_DISABLE_IPFS CURL_DISABLE_LDAP CURL_DISABLE_LDAPS CURL_DISABLE_MQTT CURL_DISABLE_POP3 \
  CURL_DISABLE_RTSP CURL_DISABLE_SMTP CURL_DISABLE_TELNET CURL_DISABLE_TFTP CURL_DISABLE_WEBSOCKETS \
  CMAKE_POSITION_INDEPENDENT_CODE
CURL_ARGS := -DCMAKE_BUILD_TYPE=Release $(foreach o,$(CURL_OFF),-D$(o)=OFF) $(foreach o,$(CURL_ON),-D$(o)=ON) \
  -DOPENSSL_ROOT_DIR=$(OPENSSL) -DOPENSSL_USE_STATIC_LIBS=TRUE -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none \
  -DCMAKE_INSTALL_PREFIX=$(CURL) -DCMAKE_INSTALL_LIBDIR=lib
$(call args_stamp,$(BUILD)/curl/args,$(CURL_ARGS))

$(BUILD)/curl/.installed: $(BUILD)/curl/args $(BUILD)/openssl/.installed
	@mkdir -p $(BUILD)/curl/build
	cd $(BUILD)/curl/build && cmake -S $(CURL_SRC) -B . -G "Unix Makefiles" $(CURL_ARGS) > $(BUILD)/curl/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/curl/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/curl/build -j$(JOBS) install > $(BUILD)/curl/build.log 2>&1 \
	    || { grep -B2 -A12 "rror" $(BUILD)/curl/build.log | head -60; exit 1; }
	touch $@

CURL_INC := -isystem $(CURL)/include
