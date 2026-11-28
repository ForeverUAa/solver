b = open(r'D:\projects\alignmentsolver\alignment test.echo', 'rb').read()
print('length', len(b), 'ECSTART', b.find(b'ECSTART1'))
for i in range(44, 136, 4):
    print(f'{i:03x}', b[i:i+4].hex(' '), int.from_bytes(b[i:i+4], 'little'), int.from_bytes(b[i:i+4], 'big'))
