"""Executable regression for the former global planner lock and custom model bypass."""
import unittest
from gateway.test_agent_parallel_models import ActualParallelAndModels
if __name__=="__main__":
    suite=unittest.defaultTestLoader.loadTestsFromTestCase(ActualParallelAndModels)
    raise SystemExit(not unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful())
