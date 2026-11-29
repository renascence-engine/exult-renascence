# TODO - it would be nice if LPATH could be set by the Makefile that
# includes us, since that has to now our path anyway.
LPATH := controller
LSRC := $(filter-out $(LPATH)/Controller_map_test.cc,$(wildcard $(LPATH)/*.cc))
LPRODUCTS := 
# Common rules
include common.mk
