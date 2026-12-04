"""Regression for offline cardinal-number dependency fallback."""
import sys
import unittest
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'CNL-Normalizer-main'))
from normalizer.numbers import normalize_numbers
from normalizer._numeric_fallback import word_to_num

class OfflineNumbersTests(unittest.TestCase):
    def test_representative_normalizations(self):
        cases={'five':'5','five hundred':'500','twenty-five':'25',
               'twenty five':'25','five hundred meters':'500 meters',
               'go up to sector alpha':'go up to sector alpha',
               'a':'a','first':'first','one hundred and fifty':'150',
               'two thousand':'2000','500':'500','': '',
               'three thousand two hundred and five':'3205'}
        for text,expected in cases.items():
            with self.subTest(text=text):self.assertEqual(normalize_numbers(text),expected)

    def test_unsupported_sequences_fail_closed(self):
        for text in ['five twenty','twenty thirty','five five','two thousand thousand','and five','fifty and']:
            with self.subTest(text=text):
                with self.assertRaises(ValueError):word_to_num(text)

if __name__=='__main__':unittest.main()
