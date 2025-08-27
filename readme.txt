How To Run:
Launch Server and Client with their respective solution files.

In the server program, type in a port number for a TCP socket.
Type in another port number for a UDP socket.
Then specify a valid file path to download files from.


In the client program, type in the resolved server address.
Then type in the server's TCP port number.
Then type in the server's UDP port number.
Then specify a port number for the client's socket.
Then, specify a valid file path to use to download files.


Arguments:
/l - Lists all the files located in the server's file path.
/d {client.ip.address.000}::{clientUDPPortNumber} {FILENAME} - Sends a request to the server to download a specified file.

If the the user types in the wrong address, it will be notified and no downloading will happen.

Config file:
The config file follows the format in the following order.
UDP_MAX_BUFFER = 1000		  
WINDOW_SIZE = 4
FAIL_COUNT = 10 

UDP_MAX_BUFFER refers to max size of each packet
WINDOW_SIZE refers to the size of window for the Go-Back-N algorithm
FAIL_COUNT refers to the number of timeouts the server allows a client before it aborts the download process