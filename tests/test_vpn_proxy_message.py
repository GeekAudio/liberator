"""A download that fails on the network says plainly that a VPN or proxy may be blocking it, and names the host tried.
(BUGS.md BUG-06: users behind a VPN, a proxy or a blocking network got a bare error.) No network: urlopen is a stand-in."""
import ssl
import unittest
import urllib.error
from types import SimpleNamespace
from unittest.mock import patch

from p1401 import downloads, engine, mirror

URL = 'https://raw.githubusercontent.com/dortania/build-repo/builds/latest.json'


class VpnProxyMessage(unittest.TestCase):
    def fail(self, error):
        fetcher = SimpleNamespace(request_headers={'User-Agent': '1401'}, ssl_context=None)

        def urlopen(request, timeout=None, context=None):
            raise error
        with patch('urllib.request.urlopen', urlopen), patch('time.sleep', lambda s: None), \
                patch.object(mirror, 'has', lambda u: False), patch.object(mirror, 'preferred', lambda: False):
            with self.assertRaises(downloads.DownloadError) as caught:
                downloads.make_request(fetcher, URL)
        return str(caught.exception)

    def test_a_reset_connection_names_the_host_and_the_vpn_or_proxy(self):
        text = self.fail(urllib.error.URLError(ConnectionResetError(10054, 'reset')))
        self.assertIn('raw.githubusercontent.com', text)
        self.assertRegex(text, r'VPN or proxy .*may be blocking')

    def test_a_tls_failure_names_the_host_and_the_vpn_or_proxy(self):
        text = self.fail(urllib.error.URLError(ssl.SSLError(1, 'CERTIFICATE_VERIFY_FAILED')))
        self.assertIn('raw.githubusercontent.com', text)
        self.assertRegex(text, r'VPN, proxy or antivirus .*may be blocking')

    def test_the_builds_network_help_names_the_host_and_the_vpn_or_proxy(self):
        text = engine.network_help(URL)
        self.assertIn('raw.githubusercontent.com', text)
        self.assertRegex(text, r'VPN or proxy .*may be blocking')

    def test_an_http_error_is_not_called_a_vpn_problem(self):
        err = urllib.error.HTTPError(URL, 404, 'Not Found', {}, None)
        text = self.fail(err)
        self.assertNotIn('VPN', text)


if __name__ == '__main__':
    unittest.main()
