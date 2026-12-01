# Teste da busca ativa pelo dongle no PC:  cd preview && make -f test_bt.mk
SRC = ../src/gateway
CXX ?= c++
CXXFLAGS = -std=c++17 -Wall -Wextra -DBT_HOST_TEST -I host_stubs_bt -I host_stubs -I $(SRC)

dist/test_bt: test_bt.cpp $(SRC)/bt_gateway.cpp $(SRC)/bt_gateway.h $(SRC)/bt_match.c $(SRC)/bt_match.h
	@mkdir -p dist
	$(CXX) $(CXXFLAGS) -x c++ -o $@ test_bt.cpp $(SRC)/bt_gateway.cpp $(SRC)/bt_match.c
	./$@

.PHONY: clean
clean:
	rm -f dist/test_bt
