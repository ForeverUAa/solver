b=open(r'D:\projects\alignmentsolver\alignment test.echo','rb').read()
for i in range(4,len(b)-3):
    v=int.from_bytes(b[i:i+4],'little')
    if 0<v<=3000:
        print(f'{i:03x}',b[i:i+4].hex(' '),v)
