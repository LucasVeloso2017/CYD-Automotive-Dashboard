# Teste do reconhecimento de carro no PC:  cd preview && make -f test_recon.mk
SRC = ../src/gateway
CXX ?= c++
CXXFLAGS = -std=c++17 -Wall -Wextra -I host_stubs -I $(SRC)
DEPS = $(SRC)/obd_frames.c $(SRC)/obd_frames.h $(SRC)/obd_pids.c $(SRC)/obd_pids.h $(SRC)/obd_recon.cpp $(SRC)/obd_recon.h $(SRC)/vehicle_profile.c $(SRC)/vehicle_profile.h recon_store_host.cpp

dist/test_recon: test_recon.cpp $(DEPS)
	@mkdir -p dist
	$(CXX) $(CXXFLAGS) -x c++ -o $@ test_recon.cpp $(SRC)/obd_frames.c $(SRC)/obd_pids.c $(SRC)/obd_recon.cpp $(SRC)/vehicle_profile.c recon_store_host.cpp
	./$@

.PHONY: clean
clean:
	rm -f dist/test_recon
