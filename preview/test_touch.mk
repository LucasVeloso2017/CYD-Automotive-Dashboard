# Teste do filtro do toque no PC:  cd preview && make -f test_touch.mk
SRC = ../src/display
CXX ?= c++
CXXFLAGS = -std=c++17 -Wall -Wextra -I $(SRC)

dist/test_touch: test_touch.cpp $(SRC)/touch_filter.c $(SRC)/touch_filter.h
	@mkdir -p dist
	$(CXX) $(CXXFLAGS) -x c++ -o $@ test_touch.cpp $(SRC)/touch_filter.c
	./$@

.PHONY: clean
clean:
	rm -f dist/test_touch
