# Teste do polling multi-PID no PC:  cd preview && make -f test_poll.mk
SRC = ../src/gateway
CXX ?= c++
CXXFLAGS = -std=c++17 -Wall -Wextra -DELM327_HOST_TEST -I host_stubs -I $(SRC)

dist/test_poll: test_poll.cpp $(SRC)/elm327_gateway.cpp $(SRC)/elm327_gateway.h $(SRC)/dtc_data.h $(SRC)/dtc_describe.c $(SRC)/dtc_describe.h $(SRC)/vehicle_profile.c $(SRC)/vehicle_profile.h $(SRC)/obd_frames.c $(SRC)/obd_pids.c $(SRC)/obd_recon.cpp recon_store_host.cpp
	@mkdir -p dist
	$(CXX) $(CXXFLAGS) -x c++ -o $@ test_poll.cpp $(SRC)/elm327_gateway.cpp $(SRC)/dtc_describe.c $(SRC)/vehicle_profile.c $(SRC)/obd_frames.c $(SRC)/obd_pids.c $(SRC)/obd_recon.cpp recon_store_host.cpp
	./$@

.PHONY: clean
clean:
	rm -f dist/test_poll
